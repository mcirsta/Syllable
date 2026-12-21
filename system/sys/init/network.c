/*
 * The network, for the admin service (admind.c): the settings of the cards
 * (interfaces.h), the name of the computer and the name servers.
 *
 * /etc/resolv.conf is a link to the file that the DHCP client writes while
 * it has an address, until the user gives name servers of their own: then it
 * is a file with those.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "admin.h"
#include "files.h"
#include "interfaces.h"
#include "network.h"

#define IFUP		"/sbin/ifup"
#define IFDOWN		"/sbin/ifdown"
#define HOST_NAME	"/etc/hostname"
#define HOSTS		"/etc/hosts"
#define LOCAL_HOST	"127.0.0.1"
#define RESOLV_CONF	"/etc/resolv.conf"
#define DHCP_SERVERS	"/run/resolv.conf"	/* of the DHCP client */
#define MAX_SERVERS	3		/* that the C library asks */
#define MAX_LABEL	63		/* of a name in the DNS, and in all: */
#define MAX_DOMAIN	253

#define BLANKS		" \t\r\n"

static int run( const char *pzProgram, const char *pzCard )
{
	int nStatus;
	pid_t hChild = fork();

	if ( hChild == 0 )
	{
		execl( pzProgram, pzProgram, pzCard, ( char * )NULL );
		_exit( 127 );
	}
	if ( hChild < 0 )
	{
		return( errno );
	}
	while ( waitpid( hChild, &nStatus, 0 ) < 0 )
	{
		if ( errno != EINTR )
		{
			return( errno );
		}
	}
	/* it says in the log what failed */
	return( ( nStatus == 0 ) ? 0 : EIO );
}

/* A card that is there, but for the one of the system itself */
static int find_card( const char *pzCard )
{
	struct ifreq sRequest;
	int nError = 0;
	int nSocket;

	if ( pzCard[0] == '\0' || strlen( pzCard ) >= IFNAMSIZ )
	{
		return( EINVAL );
	}
	memset( &sRequest, 0, sizeof( sRequest ) );
	strcpy( sRequest.ifr_name, pzCard );
	nSocket = socket( AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0 );
	if ( nSocket < 0 )
	{
		return( errno );
	}
	if ( ioctl( nSocket, SIOCGIFFLAGS, &sRequest ) < 0 )
	{
		nError = ENODEV;
	}
	else if ( sRequest.ifr_flags & IFF_LOOPBACK )
	{
		nError = EINVAL;
	}
	close( nSocket );
	return( nError );
}

int set_card( const char *pzCard, int nFlags, const char *pzAddresses )
{
	struct card_settings sOld;
	struct card_settings sNew;
	char zAddresses[ADMIN_TEXT];
	char *pzRest;
	const char *pzWord;
	int nWords = 0;
	int nError = find_card( pzCard );
	int nUpError = 0;

	if ( nError != 0 )
	{
		return( nError );
	}
	memset( &sNew, 0, sizeof( sNew ) );
	strcpy( sNew.c_zName, pzCard );
	sNew.c_bUsed = ( nFlags & ADMIN_CARD_USED ) != 0;
	sNew.c_bDhcp = ( nFlags & ADMIN_CARD_DHCP ) != 0;
	if ( !sNew.c_bDhcp )
	{
		struct in_addr *const apsAddresses[] = { &sNew.c_sAddress, &sNew.c_sMask, &sNew.c_sGateway };

		snprintf( zAddresses, sizeof( zAddresses ), "%s", pzAddresses );
		for ( pzWord = strtok_r( zAddresses, BLANKS, &pzRest ); pzWord != NULL; pzWord = strtok_r( NULL, BLANKS, &pzRest ) )
		{
			if ( nWords == 3 || inet_pton( AF_INET, pzWord, apsAddresses[nWords++] ) != 1 )
			{
				return( EINVAL );
			}
		}
	}
	/* one that is not used may have an address that is not whole yet */
	if ( sNew.c_bUsed && check_card( &sNew ) != 0 )
	{
		return( EINVAL );
	}
	/* with the settings that it has: ifdown reads them */
	read_card( pzCard, &sOld );
	run( IFDOWN, pzCard );
	nError = write_card( &sNew );
	if ( ( nError == 0 ) ? sNew.c_bUsed : sOld.c_bUsed )
	{
		nUpError = run( IFUP, pzCard );
	}
	return( ( nError != 0 ) ? nError : nUpError );
}

/* Letters, digits and "-", but not at the ends */
static int is_label( const char *pzLabel, size_t nSize )
{
	size_t i;

	if ( nSize == 0 || nSize > MAX_LABEL || pzLabel[0] == '-' || pzLabel[nSize - 1] == '-' )
	{
		return( 0 );
	}
	for ( i = 0; i < nSize; ++i )
	{
		if ( !isalnum( ( unsigned char )pzLabel[i] ) && pzLabel[i] != '-' )
		{
			return( 0 );
		}
	}
	return( 1 );
}

static int is_domain( const char *pzDomain )
{
	if ( strlen( pzDomain ) > MAX_DOMAIN )
	{
		return( 0 );
	}
	for ( ;; )
	{
		const size_t nSize = strcspn( pzDomain, "." );

		if ( !is_label( pzDomain, nSize ) )
		{
			return( 0 );
		}
		if ( pzDomain[nSize] == '\0' )
		{
			return( 1 );
		}
		pzDomain += nSize + 1;
	}
}

/* The file is the name alone */
static void write_name( FILE *psFile, char *pzLine, void *pArgument )
{
	if ( pzLine == NULL )
	{
		fprintf( psFile, "%s\n", ( const char * )pArgument );
	}
}

struct names
{
	const char *n_pzOld;
	const char *n_pzNew;
	int n_bWritten;
};

/* The computer finds its own name at LOCAL_HOST, after the names that this
 * has already */
static void write_hosts( FILE *psFile, char *pzLine, void *pArgument )
{
	struct names *psNames = pArgument;
	char zWords[ADMIN_TEXT];
	char *pzRest;
	const char *pzWord = NULL;

	if ( pzLine != NULL && strlen( pzLine ) < sizeof( zWords ) )
	{
		strcpy( zWords, pzLine );
		pzWord = strtok_r( zWords, BLANKS, &pzRest );
	}
	if ( psNames->n_bWritten || ( pzLine != NULL && ( pzWord == NULL || strcmp( pzWord, LOCAL_HOST ) != 0 ) ) )
	{
		if ( pzLine != NULL )
		{
			fprintf( psFile, "%s\n", pzLine );
		}
		return;
	}
	psNames->n_bWritten = 1;
	fprintf( psFile, LOCAL_HOST " localhost" );
	while ( pzLine != NULL && ( pzWord = strtok_r( NULL, BLANKS, &pzRest ) ) != NULL && pzWord[0] != '#' )
	{
		if ( strcmp( pzWord, "localhost" ) != 0 && strcmp( pzWord, psNames->n_pzOld ) != 0 && strcmp( pzWord, psNames->n_pzNew ) != 0 )
		{
			fprintf( psFile, " %s", pzWord );
		}
	}
	fprintf( psFile, strcmp( psNames->n_pzNew, "localhost" ) == 0 ? "\n" : " %s\n", psNames->n_pzNew );
}

int set_host_name( const char *pzName )
{
	char zOld[ADMIN_TEXT] = "";
	struct names sNames = { .n_pzOld = zOld, .n_pzNew = pzName };
	FILE *psFile;
	int nError;

	if ( !is_label( pzName, strlen( pzName ) ) )
	{
		return( EINVAL );
	}
	psFile = fopen( HOST_NAME, "re" );
	if ( psFile != NULL )
	{
		if ( fgets( zOld, sizeof( zOld ), psFile ) != NULL )
		{
			zOld[strcspn( zOld, BLANKS )] = '\0';
		}
		fclose( psFile );
	}
	nError = rewrite_file( HOSTS, 0644, write_hosts, &sNames );
	if ( nError == 0 )
	{
		nError = rewrite_file( HOST_NAME, 0644, write_name, ( void * )pzName );
	}
	if ( nError == 0 && sethostname( pzName, strlen( pzName ) ) < 0 )
	{
		nError = errno;
	}
	return( nError );
}

struct servers
{
	const char *s_pzDomain;
	struct in_addr s_asServers[MAX_SERVERS];
	int s_nCount;
};

static void write_servers( FILE *psFile, char *pzLine, void *pArgument )
{
	const struct servers *psServers = pArgument;
	char zText[INET_ADDRSTRLEN];
	int i;

	if ( pzLine != NULL )
	{
		return;
	}
	if ( psServers->s_pzDomain[0] != '\0' )
	{
		fprintf( psFile, "search %s\n", psServers->s_pzDomain );
	}
	for ( i = 0; i < psServers->s_nCount; ++i )
	{
		fprintf( psFile, "nameserver %s\n", inet_ntop( AF_INET, &psServers->s_asServers[i], zText, sizeof( zText ) ) );
	}
}

int set_name_servers( const char *pzServers, const char *pzDomain )
{
	struct servers sServers = { .s_pzDomain = pzDomain };
	char zServers[ADMIN_TEXT];
	char *pzRest;
	const char *pzWord;

	if ( pzServers[0] == '\0' && pzDomain[0] == '\0' )
	{
		return( replace_link( DHCP_SERVERS, RESOLV_CONF ) );
	}
	snprintf( zServers, sizeof( zServers ), "%s", pzServers );
	for ( pzWord = strtok_r( zServers, BLANKS, &pzRest ); pzWord != NULL; pzWord = strtok_r( NULL, BLANKS, &pzRest ) )
	{
		struct in_addr *psServer = &sServers.s_asServers[sServers.s_nCount];

		if ( sServers.s_nCount == MAX_SERVERS || inet_pton( AF_INET, pzWord, psServer ) != 1 || psServer->s_addr == 0 )
		{
			return( EINVAL );
		}
		++sServers.s_nCount;
	}
	if ( sServers.s_nCount == 0 || ( pzDomain[0] != '\0' && !is_domain( pzDomain ) ) )
	{
		return( EINVAL );
	}
	return( rewrite_file( RESOLV_CONF, 0644, write_servers, &sServers ) );
}
