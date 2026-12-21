/*
 * The accounts, which the admin service (admind.c) keeps: /etc/passwd,
 * /etc/shadow and /etc/group. A file is written anew beside the old one and
 * renamed over it, so that there is always a whole one; the lines that a
 * change is not about stay as they are.
 *
 * The people are the users from FIRST_USER on, as for the login window. Each
 * has a group of the same name and number. init makes the home when the user
 * logs in for the first time.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <shadow.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "accounts.h"
#include "admin.h"

#define PASSWD		"/etc/passwd"
#define SHADOW		"/etc/shadow"
#define GROUP		"/etc/group"
#define HOMES		"/home"
#define FIRST_USER	1000
#define END_OF_USERS	65534		/* "nobody" */

enum change_type { ADD, EDIT, DELETE };

struct change
{
	enum change_type c_nType;
	const char *c_pzUser;
	const char *c_pzLine;		/* ADD: the entry in PASSWD */
	const char *c_pzName;		/* EDIT: the full name */
	const char *c_pzHash;		/* of the password */
	gid_t c_nGroup;			/* the user's own */
	int c_bAdmin;
	int c_bFound;
};

/* Writes what is to stand for a line of the old file; pzLine is NULL at its
 * end */
typedef void line_function( FILE *psFile, char *pzLine, struct change *psChange );

static int rewrite( const char *pzPath, mode_t nMode, line_function *pWrite, struct change *psChange )
{
	char zNew[32];
	char *pzLine = NULL;
	size_t nSize = 0;
	FILE *psOld;
	FILE *psNew = NULL;
	int nError = 0;
	int nFile;

	psChange->c_bFound = 0;
	psOld = fopen( pzPath, "re" );
	if ( psOld == NULL )
	{
		return( errno );
	}
	snprintf( zNew, sizeof( zNew ), "%s.new", pzPath );
	unlink( zNew );
	nFile = open( zNew, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600 );
	if ( nFile < 0 || fchmod( nFile, nMode ) < 0 || ( psNew = fdopen( nFile, "w" ) ) == NULL )
	{
		nError = errno;
		if ( nFile >= 0 )
		{
			close( nFile );
			unlink( zNew );
		}
		fclose( psOld );
		return( nError );
	}
	while ( getline( &pzLine, &nSize, psOld ) > 0 )
	{
		pzLine[strcspn( pzLine, "\n" )] = '\0';
		pWrite( psNew, pzLine, psChange );
	}
	if ( ferror( psOld ) )
	{
		nError = EIO;
	}
	pWrite( psNew, NULL, psChange );
	if ( fflush( psNew ) != 0 || fsync( nFile ) < 0 )
	{
		nError = errno;
	}
	else if ( ferror( psNew ) )
	{
		nError = EIO;
	}
	fclose( psNew );
	fclose( psOld );
	free( pzLine );
	if ( nError == 0 && rename( zNew, pzPath ) < 0 )
	{
		nError = errno;
	}
	if ( nError != 0 )
	{
		unlink( zNew );
	}
	return( nError );
}

/* Whether the line is the entry of that name */
static int is_entry( const char *pzLine, const char *pzName )
{
	size_t nLength = strlen( pzName );

	return( strncmp( pzLine, pzName, nLength ) == 0 && pzLine[nLength] == ':' );
}

/* The field of an entry with that number, from 0 on, and what follows it, or
 * NULL */
static char *get_field( char *pzLine, int nField )
{
	for ( ; nField > 0 && pzLine != NULL; --nField )
	{
		pzLine = strchr( pzLine, ':' );
		pzLine = ( pzLine == NULL ) ? NULL : pzLine + 1;
	}
	return( pzLine );
}

static void write_passwd( FILE *psFile, char *pzLine, struct change *psChange )
{
	char *pzName;
	char *pzRest;

	if ( pzLine == NULL )
	{
		if ( psChange->c_nType == ADD )
		{
			fprintf( psFile, "%s\n", psChange->c_pzLine );
		}
		return;
	}
	pzName = get_field( pzLine, 4 );
	pzRest = ( pzName == NULL ) ? NULL : strchr( pzName, ':' );
	if ( !is_entry( pzLine, psChange->c_pzUser ) || ( psChange->c_nType == EDIT && pzRest == NULL ) )
	{
		fprintf( psFile, "%s\n", pzLine );
	}
	else if ( psChange->c_nType == EDIT )
	{
		fprintf( psFile, "%.*s%s%s\n", ( int )( pzName - pzLine ), pzLine, psChange->c_pzName, pzRest );
	}
}

/* The password and the day of its change are new, the rest of an entry
 * stays */
static void write_shadow( FILE *psFile, char *pzLine, struct change *psChange )
{
	const char *pzRest = "0:99999:7:::";

	if ( pzLine != NULL && !is_entry( pzLine, psChange->c_pzUser ) )
	{
		fprintf( psFile, "%s\n", pzLine );
	}
	else if ( !psChange->c_bFound && psChange->c_nType != DELETE )
	{
		pzLine = ( pzLine == NULL ) ? NULL : get_field( pzLine, 3 );
		fprintf( psFile, "%s:%s:%lld:%s\n", psChange->c_pzUser, psChange->c_pzHash, ( long long )time( NULL ) / 86400,
			 ( pzLine == NULL ) ? pzRest : pzLine );
		psChange->c_bFound = 1;
	}
}

static void write_group( FILE *psFile, char *pzLine, struct change *psChange )
{
	const char *pzMember;
	const char *pzComma = "";
	char *pzMembers;
	int bAdmins;

	if ( pzLine == NULL )
	{
		if ( psChange->c_nType == ADD )
		{
			fprintf( psFile, "%s:x:%u:\n", psChange->c_pzUser, ( unsigned )psChange->c_nGroup );
		}
		return;
	}
	bAdmins = is_entry( pzLine, ADMIN_GROUP );
	pzMembers = get_field( pzLine, 3 );
	if ( pzMembers == NULL || ( psChange->c_nType == EDIT && !bAdmins ) )
	{
		fprintf( psFile, "%s\n", pzLine );
		return;
	}
	/* for a new user it is one that is_left_over() */
	if ( psChange->c_nType != EDIT && is_entry( pzLine, psChange->c_pzUser ) )
	{
		return;
	}
	fprintf( psFile, "%.*s", ( int )( pzMembers - pzLine ), pzLine );
	while ( ( pzMember = strsep( &pzMembers, "," ) ) != NULL )
	{
		if ( pzMember[0] != '\0' && strcmp( pzMember, psChange->c_pzUser ) != 0 )
		{
			fprintf( psFile, "%s%s", pzComma, pzMember );
			pzComma = ",";
		}
	}
	if ( bAdmins && psChange->c_bAdmin )
	{
		fprintf( psFile, "%s%s", pzComma, psChange->c_pzUser );
	}
	fprintf( psFile, "\n" );
}

static int is_person( uid_t nUser )
{
	return( nUser >= FIRST_USER && nUser < END_OF_USERS );
}

/* A small letter, then small letters, digits, "_" and "-", as on Linux; it is
 * the name of the home too */
static int is_login_name( const char *pzUser )
{
	const char *p;

	if ( !islower( ( unsigned char )pzUser[0] ) || strlen( pzUser ) >= ADMIN_NAME )
	{
		return( 0 );
	}
	for ( p = pzUser; *p != '\0'; ++p )
	{
		if ( !islower( ( unsigned char )*p ) && !isdigit( ( unsigned char )*p ) && *p != '_' && *p != '-' )
		{
			return( 0 );
		}
	}
	return( 1 );
}

/* Any text that does not break the line of PASSWD */
static int is_full_name( const char *pzName )
{
	const char *p;

	for ( p = pzName; *p != '\0'; ++p )
	{
		if ( *p == ':' || iscntrl( ( unsigned char )*p ) )
		{
			return( 0 );
		}
	}
	return( 1 );
}

/* Whether somebody can prove a password in SHADOW: not when it is locked */
static int has_password( const char *pzUser )
{
	struct spwd *psShadow = getspnam( pzUser );

	return( psShadow != NULL && psShadow->sp_pwdp[0] != '\0' && strchr( "!*x", psShadow->sp_pwdp[0] ) == NULL );
}

/* Whether the user is a member of the administrators, and whether another
 * user is, who can do their tasks */
static void find_admins( const char *pzUser, int *pbAdmin, int *pbOther )
{
	struct group *psGroup = getgrnam( ADMIN_GROUP );
	char **ppzMember;

	*pbAdmin = 0;
	*pbOther = 0;
	for ( ppzMember = ( psGroup == NULL ) ? NULL : psGroup->gr_mem; ppzMember != NULL && *ppzMember != NULL; ++ppzMember )
	{
		if ( strcmp( *ppzMember, pzUser ) == 0 )
		{
			*pbAdmin = 1;
		}
		else if ( getpwnam( *ppzMember ) != NULL && has_password( *ppzMember ) )
		{
			*pbOther = 1;
		}
	}
}

/* Makes the hash, with a new salt, in the buffer of crypt() */
static int hash_password( const char *pzPassword, const char **ppzHash )
{
	static const char zLetters[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
	unsigned char anRandom[16];
	char zSalt[3 + sizeof( anRandom ) + 1] = "$6$";
	size_t i;

	if ( pzPassword[0] == '\0' )
	{
		return( EINVAL );
	}
	if ( getrandom( anRandom, sizeof( anRandom ), 0 ) != sizeof( anRandom ) )
	{
		return( EIO );
	}
	for ( i = 0; i < sizeof( anRandom ); ++i )
	{
		zSalt[3 + i] = zLetters[anRandom[i] % 64];
	}
	*ppzHash = crypt( pzPassword, zSalt );
	/* it is "*" when the password cannot be used */
	return( ( *ppzHash == NULL || ( *ppzHash )[0] != '$' ) ? EINVAL : 0 );
}

/* Whether a group of that name can be replaced by that of a new user: it is
 * what a change left that was cut off between the files, as nobody is in it */
static int is_left_over( const char *pzUser )
{
	struct group *psGroup = getgrnam( pzUser );
	struct passwd *psUser;
	int bUsed;

	if ( psGroup == NULL )
	{
		return( 1 );
	}
	bUsed = !is_person( psGroup->gr_gid ) || psGroup->gr_mem[0] != NULL;
	setpwent();
	while ( !bUsed && ( psUser = getpwent() ) != NULL )
	{
		bUsed = psUser->pw_gid == psGroup->gr_gid;
	}
	endpwent();
	return( !bUsed );
}

/* The number for a new user: that of the home, when there is one that a
 * deleted user of this name has left, else one that no user, group or home
 * has had, so that nobody gets the files of a deleted user. */
static int find_number( const char *pzUser, uid_t *pnUser )
{
	char zHome[sizeof( HOMES ) + 1 + NAME_MAX];
	struct passwd *psUser;
	struct group *psGroup;
	struct dirent *psEntry;
	struct stat sStat;
	uid_t nUser = FIRST_USER;
	DIR *pDir;

	snprintf( zHome, sizeof( zHome ), "%s/%s", HOMES, pzUser );
	if ( lstat( zHome, &sStat ) == 0 )
	{
		*pnUser = sStat.st_uid;
		psGroup = getgrgid( sStat.st_uid );
		return( ( S_ISDIR( sStat.st_mode ) && is_person( sStat.st_uid ) && getpwuid( sStat.st_uid ) == NULL &&
			  ( psGroup == NULL || strcmp( psGroup->gr_name, pzUser ) == 0 ) ) ? 0 : EEXIST );
	}
	setpwent();
	while ( ( psUser = getpwent() ) != NULL )
	{
		nUser = ( is_person( psUser->pw_uid ) && psUser->pw_uid >= nUser ) ? psUser->pw_uid + 1 : nUser;
	}
	endpwent();
	setgrent();
	while ( ( psGroup = getgrent() ) != NULL )
	{
		nUser = ( is_person( psGroup->gr_gid ) && psGroup->gr_gid >= nUser ) ? psGroup->gr_gid + 1 : nUser;
	}
	endgrent();
	pDir = opendir( HOMES );
	while ( pDir != NULL && ( psEntry = readdir( pDir ) ) != NULL )
	{
		snprintf( zHome, sizeof( zHome ), "%s/%s", HOMES, psEntry->d_name );
		if ( lstat( zHome, &sStat ) == 0 && is_person( sStat.st_uid ) && sStat.st_uid >= nUser )
		{
			nUser = sStat.st_uid + 1;
		}
	}
	if ( pDir != NULL )
	{
		closedir( pDir );
	}
	*pnUser = nUser;
	return( is_person( nUser ) ? 0 : ENOSPC );
}

int add_account( const char *pzUser, const char *pzName, const char *pzPassword, int bAdmin )
{
	struct change sChange = { .c_nType = ADD, .c_pzUser = pzUser, .c_bAdmin = bAdmin };
	char zLine[2 * ADMIN_NAME + ADMIN_TEXT + 64];
	uid_t nUser;
	int nError;

	if ( !is_login_name( pzUser ) || !is_full_name( pzName ) )
	{
		return( EINVAL );
	}
	if ( getpwnam( pzUser ) != NULL || !is_left_over( pzUser ) )
	{
		return( EEXIST );
	}
	nError = find_number( pzUser, &nUser );
	if ( nError == 0 )
	{
		nError = hash_password( pzPassword, &sChange.c_pzHash );
	}
	if ( nError != 0 )
	{
		return( nError );
	}
	snprintf( zLine, sizeof( zLine ), "%s:x:%u:%u:%s:%s/%s:/bin/bash", pzUser, ( unsigned )nUser, ( unsigned )nUser, pzName, HOMES, pzUser );
	sChange.c_pzLine = zLine;
	sChange.c_nGroup = nUser;
	/* the entry in PASSWD is the last one: with it there is the user */
	nError = rewrite( GROUP, 0644, write_group, &sChange );
	if ( nError == 0 )
	{
		nError = rewrite( SHADOW, 0600, write_shadow, &sChange );
	}
	if ( nError == 0 )
	{
		nError = rewrite( PASSWD, 0644, write_passwd, &sChange );
	}
	if ( nError != 0 )
	{
		sChange.c_nType = DELETE;
		rewrite( SHADOW, 0600, write_shadow, &sChange );
		rewrite( GROUP, 0644, write_group, &sChange );
	}
	return( nError );
}

int edit_account( const char *pzUser, const char *pzName, int bAdmin )
{
	struct change sChange = { .c_nType = EDIT, .c_pzUser = pzUser, .c_pzName = pzName, .c_bAdmin = bAdmin };
	struct passwd *psUser = getpwnam( pzUser );
	int bNewName;
	int bWasAdmin;
	int bOther;
	int nError = 0;

	if ( psUser == NULL )
	{
		return( ENOENT );
	}
	if ( !is_person( psUser->pw_uid ) || !is_full_name( pzName ) )
	{
		return( EINVAL );
	}
	bNewName = strcmp( psUser->pw_gecos, pzName ) != 0;
	find_admins( pzUser, &bWasAdmin, &bOther );
	if ( bWasAdmin && !bAdmin && !bOther )
	{
		return( EBUSY );
	}
	if ( bNewName )
	{
		nError = rewrite( PASSWD, 0644, write_passwd, &sChange );
	}
	if ( nError == 0 && bWasAdmin != bAdmin )
	{
		nError = rewrite( GROUP, 0644, write_group, &sChange );
	}
	return( nError );
}

int delete_account( const char *pzUser )
{
	struct change sChange = { .c_nType = DELETE, .c_pzUser = pzUser };
	struct passwd *psUser = getpwnam( pzUser );
	int bAdmin;
	int bOther;
	int nError;

	if ( psUser == NULL )
	{
		return( ENOENT );
	}
	if ( !is_person( psUser->pw_uid ) )
	{
		return( EINVAL );
	}
	find_admins( pzUser, &bAdmin, &bOther );
	if ( bAdmin && !bOther )
	{
		return( EBUSY );
	}
	/* PASSWD is the last one, so that it can be done again when it was cut
	 * off */
	nError = rewrite( GROUP, 0644, write_group, &sChange );
	if ( nError == 0 )
	{
		nError = rewrite( SHADOW, 0600, write_shadow, &sChange );
	}
	if ( nError == 0 )
	{
		nError = rewrite( PASSWD, 0644, write_passwd, &sChange );
	}
	return( nError );
}

int set_password( const char *pzUser, const char *pzPassword )
{
	struct change sChange = { .c_nType = EDIT, .c_pzUser = pzUser };
	struct passwd *psUser = getpwnam( pzUser );
	int nError;

	if ( psUser == NULL )
	{
		return( ENOENT );
	}
	if ( psUser->pw_uid != 0 && !is_person( psUser->pw_uid ) )
	{
		return( EINVAL );
	}
	nError = hash_password( pzPassword, &sChange.c_pzHash );
	return( ( nError != 0 ) ? nError : rewrite( SHADOW, 0600, write_shadow, &sChange ) );
}
