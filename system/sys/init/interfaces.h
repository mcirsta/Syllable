/*
 * The settings of the network cards, in /etc/network/interfaces as Debian
 * has them (interfaces.c). ifup puts them in force, the admin service
 * changes them, and the page Network of the settings shows them.
 */
#ifndef _INTERFACES_H
#define _INTERFACES_H

#include <net/if.h>
#include <netinet/in.h>

#define INTERFACES	"/etc/network/interfaces"

struct card_settings
{
	char c_zName[IFNAMSIZ];
	int c_bUsed;			/* from the start of the system on */
	int c_bDhcp;			/* it gets its address from the network, else: */
	struct in_addr c_sAddress;
	struct in_addr c_sMask;
	struct in_addr c_sGateway;	/* 0.0.0.0 without one */
};

#ifdef __cplusplus
extern "C" {
#endif

/* A card that the file does not have is not used, and has DHCP. */
void read_card( const char *pzName, struct card_settings *psCard );

/* 0, or what is wrong when a card cannot have these: a fixed address must be
 * one of a computer in the network that the mask gives, and so must the
 * gateway */
enum { WRONG_ADDRESS = 1, WRONG_MASK, WRONG_GATEWAY };
int check_card( const struct card_settings *psCard );

/* Writes them, and leaves the rest of the file as it is. Returns 0 or an
 * errno value. */
int write_card( const struct card_settings *psCard );

/* The name of the used card with that number, from 0 on; 0 when there are no
 * more */
int get_used_card( int nIndex, char *pzName );

#ifdef __cplusplus
}
#endif

#endif
