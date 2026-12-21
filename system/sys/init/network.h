/*
 * The tasks of the admin service for the network (network.c). Each returns 0
 * or an errno value.
 */
#ifndef _NETWORK_H
#define _NETWORK_H

/* Gives a card new settings, nFlags of ADMIN_CARD_* and the text of
 * ADMIN_SET_CARD, and has it use them at once */
int set_card( const char *pzCard, int nFlags, const char *pzAddresses );

/* A name of letters, digits and "-", for the system now and after a start */
int set_host_name( const char *pzName );

/* The name servers, divided by blanks, and the domain in which names without
 * a dot are looked for. Without both they are those that the network says. */
int set_name_servers( const char *pzServers, const char *pzDomain );

#endif
