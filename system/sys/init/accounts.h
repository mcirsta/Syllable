/*
 * The accounts, which the admin service keeps (accounts.c). The functions
 * return 0 or an errno value: EINVAL for a name or a password that cannot be
 * used and for a user who is the system's own, EEXIST for a user or a group
 * that is there already, ENOENT for a user who is not there, EBUSY when no
 * administrator would be left.
 */
#ifndef _ACCOUNTS_H
#define _ACCOUNTS_H

int add_account( const char *pzUser, const char *pzName, const char *pzPassword, int bAdmin );
int edit_account( const char *pzUser, const char *pzName, int bAdmin );
int delete_account( const char *pzUser );
/* root's too */
int set_password( const char *pzUser, const char *pzPassword );

#endif
