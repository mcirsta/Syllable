/*
 * admind: the admin service, which does the tasks that only root may do for
 * the programs of the users (docs/admin-service.md). init listens on the
 * socket /run/admin and starts this program, as root, when a program
 * connects; it gets the socket as file 3, takes all connections, and ends
 * when it has had none for a minute.
 *
 * A program sends a struct admin_request for each task and gets a struct
 * admin_reply (admin.h). The kernel says which user is at the other end of a
 * connection. Root may do every task; another user must be in the group
 * wheel and prove with their own password who they are, once for the
 * connection. A wrong password is answered after two seconds. Each task
 * done goes to the system log with the user's name. A user who is no
 * administrator may only change their own password, with the one they have:
 * such a user has one connection at a time, which is closed after its answer,
 * or after a few seconds without a request, so that the places are left to
 * the administrators.
 *
 * The connections are served one request at a time, in this one thread.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <poll.h>
#include <pwd.h>
#include <shadow.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>
#include <linux/rtc.h>

#include "accounts.h"
#include "admin.h"
#include "files.h"
#include "network.h"

#define LISTEN_FILE	3		/* the socket, from init */
#define MAX_CLIENTS	16
#define IDLE_TIME	60000		/* ms without a connection */
#define WRONG_DELAY	2000		/* ms before a wrong password is answered */
#define OTHER_TIME	5000		/* ms that one who is no administrator has */
#define ZONEINFO	"/usr/share/zoneinfo"
#define LOCALTIME	"/etc/localtime"
#define RTC		"/dev/misc/rtc"
/* 2070-01-01: the battery-backed clock has two digits for the year */
#define END_OF_CLOCK	3155760000LL

static struct client
{
	int c_nFile;			/* -1 when the place is free */
	char c_zUser[LOGIN_NAME_MAX];
	uid_t c_nUser;
	int c_bRoot;
	int c_bAdmin;			/* when the connection was made */
	int64_t c_nCloseAt;		/* ms; 0 for an administrator */
	int c_bProven;
	struct admin_request c_sRequest;
	size_t c_nRead;			/* of c_sRequest */
	int64_t c_nAnswerAt;		/* ms; 0 when no answer waits */
	int c_nAnswer;
} g_asClients[MAX_CLIENTS];

static int64_t get_ms( void )
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return( ( int64_t )sTime.tv_sec * 1000 + sTime.tv_nsec / 1000000 );
}

static void close_client( struct client *psClient )
{
	close( psClient->c_nFile );
	explicit_bzero( psClient, sizeof( *psClient ) );
	psClient->c_nFile = -1;
}

static int is_admin( const struct client *psClient );

static void accept_client( void )
{
	struct client *psClient = NULL;
	struct ucred sCred;
	socklen_t nSize = sizeof( sCred );
	struct passwd *psUser;
	int nFile;
	int i;

	nFile = accept4( LISTEN_FILE, NULL, NULL, SOCK_CLOEXEC );
	if ( nFile < 0 )
	{
		return;
	}
	for ( i = 0; i < MAX_CLIENTS && psClient == NULL; ++i )
	{
		if ( g_asClients[i].c_nFile < 0 )
		{
			psClient = &g_asClients[i];
		}
	}
	if ( psClient == NULL || getsockopt( nFile, SOL_SOCKET, SO_PEERCRED, &sCred, &nSize ) < 0 )
	{
		close( nFile );
		return;
	}
	psUser = getpwuid( sCred.uid );
	psClient->c_nFile = nFile;
	psClient->c_nUser = sCred.uid;
	psClient->c_bRoot = sCred.uid == 0;
	psClient->c_bProven = psClient->c_bRoot;
	if ( psUser != NULL )
	{
		snprintf( psClient->c_zUser, sizeof( psClient->c_zUser ), "%s", psUser->pw_name );
	}
	else
	{
		/* a user without a name is no administrator */
		snprintf( psClient->c_zUser, sizeof( psClient->c_zUser ), "%u", ( unsigned )sCred.uid );
	}
	psClient->c_bAdmin = is_admin( psClient );
	if ( !psClient->c_bAdmin )
	{
		for ( i = 0; i < MAX_CLIENTS; ++i )
		{
			if ( &g_asClients[i] != psClient && g_asClients[i].c_nFile >= 0 && g_asClients[i].c_nUser == sCred.uid )
			{
				close_client( psClient );
				return;
			}
		}
		psClient->c_nCloseAt = get_ms() + OTHER_TIME;
	}
}

static int is_admin( const struct client *psClient )
{
	struct group *psGroup = getgrnam( ADMIN_GROUP );
	char **ppzMember;

	if ( psClient->c_bRoot )
	{
		return( 1 );
	}
	for ( ppzMember = ( psGroup == NULL ) ? NULL : psGroup->gr_mem; ppzMember != NULL && *ppzMember != NULL; ++ppzMember )
	{
		if ( strcmp( *ppzMember, psClient->c_zUser ) == 0 )
		{
			return( 1 );
		}
	}
	return( 0 );
}

/* As the login window checks it: without a password in /etc/shadow the empty
 * one is right. */
static int is_password( const char *pzUser, const char *pzPassword )
{
	struct spwd *psUser = getspnam( pzUser );
	const char *pzHash;

	if ( psUser == NULL )
	{
		return( 0 );
	}
	if ( psUser->sp_pwdp[0] == '\0' )
	{
		return( pzPassword[0] == '\0' );
	}
	pzHash = crypt( pzPassword, psUser->sp_pwdp );
	return( pzHash != NULL && strcmp( pzHash, psUser->sp_pwdp ) == 0 );
}

static int set_time( const struct client *psClient, int64_t nTime )
{
	struct timespec sTime = { nTime / 1000000, nTime % 1000000 * 1000 };
	struct rtc_time sClock;
	struct tm sDate;
	char zDate[32];
	int nFile;

	if ( nTime < 0 || sTime.tv_sec >= END_OF_CLOCK )
	{
		return( EINVAL );
	}
	if ( clock_settime( CLOCK_REALTIME, &sTime ) < 0 )
	{
		return( errno );
	}
	gmtime_r( &sTime.tv_sec, &sDate );
	strftime( zDate, sizeof( zDate ), "%Y-%m-%d %H:%M:%S", &sDate );
	syslog( LOG_NOTICE, "%s set the time to %s UTC", psClient->c_zUser, zDate );
	memset( &sClock, 0, sizeof( sClock ) );
	sClock.tm_sec = sDate.tm_sec;
	sClock.tm_min = sDate.tm_min;
	sClock.tm_hour = sDate.tm_hour;
	sClock.tm_mday = sDate.tm_mday;
	sClock.tm_mon = sDate.tm_mon;
	sClock.tm_year = sDate.tm_year;
	/* the time is set when this fails, so only the log says it */
	nFile = open( RTC, O_RDONLY | O_CLOEXEC );
	if ( nFile < 0 || ioctl( nFile, RTC_SET_TIME, &sClock ) < 0 )
	{
		syslog( LOG_ERR, "the battery-backed clock was not set: %s", strerror( errno ) );
	}
	if ( nFile >= 0 )
	{
		close( nFile );
	}
	return( 0 );
}

/* A name of /usr/share/zoneinfo: letters, digits, "_", "-" and "+", in parts
 * divided by single "/" */
static int is_zone_name( const char *pzZone )
{
	const char *p;

	if ( !isalnum( ( unsigned char )pzZone[0] ) )
	{
		return( 0 );
	}
	for ( p = pzZone; *p != '\0'; ++p )
	{
		if ( *p == '/' ? ( p[1] == '/' || p[1] == '\0' ) : ( !isalnum( ( unsigned char )*p ) && strchr( "_-+", *p ) == NULL ) )
		{
			return( 0 );
		}
	}
	return( 1 );
}

static int set_time_zone( const struct client *psClient, const char *pzZone )
{
	char zPath[sizeof( ZONEINFO ) + ADMIN_TEXT];
	char azMagic[4];
	struct stat sStat;
	int nError;
	int nFile;
	int bZone;

	if ( !is_zone_name( pzZone ) )
	{
		return( EINVAL );
	}
	snprintf( zPath, sizeof( zPath ), "%s/%s", ZONEINFO, pzZone );
	/* one that the C library reads */
	nFile = open( zPath, O_RDONLY | O_CLOEXEC );
	if ( nFile < 0 )
	{
		return( ( errno == ENOENT ) ? EINVAL : errno );
	}
	bZone = fstat( nFile, &sStat ) == 0 && S_ISREG( sStat.st_mode ) &&
		read( nFile, azMagic, sizeof( azMagic ) ) == sizeof( azMagic ) && memcmp( azMagic, "TZif", 4 ) == 0;
	close( nFile );
	if ( !bZone )
	{
		return( EINVAL );
	}
	nError = replace_link( zPath, LOCALTIME );
	if ( nError == 0 )
	{
		syslog( LOG_NOTICE, "%s set the time zone to %s", psClient->c_zUser, pzZone );
	}
	return( nError );
}

static void answer( struct client *psClient, int nError )
{
	struct admin_reply sReply = { nError };

	if ( send( psClient->c_nFile, &sReply, sizeof( sReply ), MSG_NOSIGNAL | MSG_DONTWAIT ) != sizeof( sReply ) )
	{
		close_client( psClient );
	}
}

/* The last thing for one who is no administrator */
static void finish_task( struct client *psClient, int nError )
{
	answer( psClient, nError );
	if ( psClient->c_nFile >= 0 && !psClient->c_bAdmin )
	{
		close_client( psClient );
	}
}

static void delay_wrong( struct client *psClient )
{
	syslog( LOG_WARNING, "a wrong password of %s", psClient->c_zUser );
	psClient->c_nAnswerAt = get_ms() + WRONG_DELAY;
	psClient->c_nAnswer = EACCES;
	if ( psClient->c_nCloseAt != 0 )
	{
		psClient->c_nCloseAt = psClient->c_nAnswerAt + OTHER_TIME;
	}
}

/* A task for the account pzUser: does it, and has the log say so */
static int do_account( const struct client *psClient, const char *pzUser )
{
	const struct admin_request *psRequest = &psClient->c_sRequest;
	const char *pzDone;
	int nError;

	switch ( psRequest->ar_nTask )
	{
	case ADMIN_ADD_USER:
		pzDone = "added the user";
		nError = add_account( pzUser, psRequest->ar_zText, psRequest->ar_zNew, psRequest->ar_nValue != 0 );
		break;
	case ADMIN_EDIT_USER:
		pzDone = psRequest->ar_nValue ? "changed the administrator" : "changed the user";
		nError = edit_account( pzUser, psRequest->ar_zText, psRequest->ar_nValue != 0 );
		break;
	case ADMIN_DELETE_USER:
		pzDone = "deleted the user";
		nError = ( strcmp( pzUser, psClient->c_zUser ) == 0 ) ? EBUSY : delete_account( pzUser );
		break;
	default:
		pzDone = "changed the password of";
		nError = set_password( pzUser, psRequest->ar_zNew );
		break;
	}
	if ( nError == 0 )
	{
		syslog( LOG_NOTICE, "%s %s %s", psClient->c_zUser, pzDone, pzUser );
	}
	return( nError );
}

/* A task for the network: does it, and has the log say so */
static int do_network( const struct client *psClient )
{
	const struct admin_request *psRequest = &psClient->c_sRequest;
	const char *pzName = psRequest->ar_zText;
	const char *pzDone;
	int nError;

	switch ( psRequest->ar_nTask )
	{
	case ADMIN_SET_CARD:
		pzDone = "changed the network card";
		pzName = psRequest->ar_zName;
		nError = set_card( pzName, psRequest->ar_nValue, psRequest->ar_zText );
		break;
	case ADMIN_SET_HOST_NAME:
		pzDone = "set the name of the computer to";
		nError = set_host_name( pzName );
		break;
	default:
		pzDone = "set the name servers to";
		nError = set_name_servers( pzName, psRequest->ar_zNew );
		pzName = ( pzName[0] == '\0' ) ? "those of the network" : pzName;
		break;
	}
	if ( nError == 0 )
	{
		syslog( LOG_NOTICE, "%s %s %s", psClient->c_zUser, pzDone, pzName );
	}
	return( nError );
}

/* Does the task that psClient asked for, and answers, or says when */
static void do_task( struct client *psClient )
{
	struct admin_request *psRequest = &psClient->c_sRequest;
	int nError = 0;

	if ( memchr( psRequest->ar_zText, '\0', sizeof( psRequest->ar_zText ) ) == NULL ||
	     memchr( psRequest->ar_zName, '\0', sizeof( psRequest->ar_zName ) ) == NULL ||
	     memchr( psRequest->ar_zNew, '\0', sizeof( psRequest->ar_zNew ) ) == NULL )
	{
		nError = EINVAL;
	}
	else if ( psRequest->ar_nTask == ADMIN_CHANGE_PASSWORD )
	{
		if ( psClient->c_bRoot || is_password( psClient->c_zUser, psRequest->ar_zText ) )
		{
			nError = do_account( psClient, psClient->c_zUser );
		}
		else
		{
			delay_wrong( psClient );
		}
	}
	else if ( psRequest->ar_nTask == ADMIN_PROVE )
	{
		if ( !is_admin( psClient ) )
		{
			nError = EPERM;
		}
		else if ( psClient->c_bRoot || is_password( psClient->c_zUser, psRequest->ar_zText ) )
		{
			psClient->c_bProven = 1;
			nError = 0;
		}
		else
		{
			delay_wrong( psClient );
		}
	}
	else if ( !psClient->c_bProven || !is_admin( psClient ) )
	{
		nError = is_admin( psClient ) ? EACCES : EPERM;
	}
	else
	{
		switch ( psRequest->ar_nTask )
		{
		case ADMIN_SET_TIME:
			nError = set_time( psClient, psRequest->ar_nTime );
			break;
		case ADMIN_SET_TIME_ZONE:
			nError = set_time_zone( psClient, psRequest->ar_zText );
			break;
		case ADMIN_ADD_USER:
		case ADMIN_EDIT_USER:
		case ADMIN_DELETE_USER:
		case ADMIN_SET_PASSWORD:
			nError = do_account( psClient, psRequest->ar_zName );
			break;
		case ADMIN_SET_CARD:
		case ADMIN_SET_HOST_NAME:
		case ADMIN_SET_NAME_SERVERS:
			nError = do_network( psClient );
			break;
		default:
			nError = ENOSYS;
			break;
		}
	}
	explicit_bzero( psRequest, sizeof( *psRequest ) );
	psClient->c_nRead = 0;
	if ( psClient->c_nAnswerAt == 0 )
	{
		finish_task( psClient, nError );
	}
}

static void read_request( struct client *psClient )
{
	ssize_t nSize = read( psClient->c_nFile, ( char * )&psClient->c_sRequest + psClient->c_nRead,
			      sizeof( psClient->c_sRequest ) - psClient->c_nRead );

	if ( nSize <= 0 )
	{
		if ( nSize == 0 || errno != EINTR )
		{
			close_client( psClient );
		}
		return;
	}
	psClient->c_nRead += nSize;
	if ( psClient->c_nRead == sizeof( psClient->c_sRequest ) )
	{
		do_task( psClient );
	}
}

int main( void )
{
	struct pollfd asFiles[MAX_CLIENTS + 1];
	struct client *apsClients[MAX_CLIENTS + 1];
	int i;

	if ( fcntl( LISTEN_FILE, F_GETFD ) < 0 )
	{
		fprintf( stderr, "admind: init starts it, with its socket as file %d\n", LISTEN_FILE );
		return( 1 );
	}
	/* the programs that it starts do not get the socket */
	fcntl( LISTEN_FILE, F_SETFD, FD_CLOEXEC );
	signal( SIGPIPE, SIG_IGN );
	openlog( "admind", 0, LOG_AUTHPRIV );
	for ( i = 0; i < MAX_CLIENTS; ++i )
	{
		g_asClients[i].c_nFile = -1;
	}
	for ( ;; )
	{
		int64_t nNow = get_ms();
		int nTimeout = -1;
		int nCount = 0;
		int bClients = 0;

		asFiles[nCount].fd = LISTEN_FILE;
		asFiles[nCount].events = POLLIN;
		apsClients[nCount++] = NULL;
		for ( i = 0; i < MAX_CLIENTS; ++i )
		{
			struct client *psClient = &g_asClients[i];

			if ( psClient->c_nFile >= 0 && psClient->c_nCloseAt != 0 && psClient->c_nCloseAt <= nNow )
			{
				close_client( psClient );
			}
			if ( psClient->c_nFile >= 0 && psClient->c_nAnswerAt != 0 && psClient->c_nAnswerAt <= nNow )
			{
				psClient->c_nAnswerAt = 0;
				/* closes the connection when the program has gone */
				finish_task( psClient, psClient->c_nAnswer );
			}
			if ( psClient->c_nFile < 0 )
			{
				continue;
			}
			bClients = 1;
			if ( psClient->c_nCloseAt != 0 )
			{
				int nLeft = psClient->c_nCloseAt - nNow;

				nTimeout = ( nTimeout < 0 || nLeft < nTimeout ) ? nLeft : nTimeout;
			}
			if ( psClient->c_nAnswerAt != 0 )
			{
				int nLeft = psClient->c_nAnswerAt - nNow;

				nTimeout = ( nTimeout < 0 || nLeft < nTimeout ) ? nLeft : nTimeout;
				continue;
			}
			asFiles[nCount].fd = psClient->c_nFile;
			asFiles[nCount].events = POLLIN;
			apsClients[nCount++] = psClient;
		}
		if ( !bClients )
		{
			nTimeout = IDLE_TIME;
		}
		i = poll( asFiles, nCount, nTimeout );
		if ( i < 0 && errno != EINTR )
		{
			syslog( LOG_ERR, "poll: %s", strerror( errno ) );
			return( 1 );
		}
		if ( i == 0 && !bClients )
		{
			return( 0 );
		}
		for ( i = 1; i < nCount; ++i )
		{
			if ( asFiles[i].revents != 0 )
			{
				read_request( apsClients[i] );
			}
		}
		if ( asFiles[0].revents & POLLIN )
		{
			accept_client();
		}
	}
}
