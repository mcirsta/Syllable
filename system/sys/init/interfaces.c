/*
 * The settings of the network cards (interfaces.h): the part of Debian's
 * interfaces(5) that Syllable needs.
 *
 *	auto eth0
 *	iface eth0 inet static
 *		address 192.168.1.5
 *		netmask 255.255.255.0
 *		gateway 192.168.1.1
 *
 * "auto" names the cards that are used, and the method is "dhcp" or
 * "static". The mask may also be a number of bits, there or after the
 * address and a "/". Everything else in the file is left alone.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "files.h"
#include "interfaces.h"

#define BLANKS	" \t\r\n"

static int is_word( const char *pzWord, const char *pzOther )
{
	return( pzWord != NULL && strcmp( pzWord, pzOther ) == 0 );
}

/* The words that begin a part of the file, which the lines after them belong
 * to */
static int is_part( const char *pzWord )
{
	return( is_word( pzWord, "iface" ) || is_word( pzWord, "auto" ) || is_word( pzWord, "mapping" ) || is_word( pzWord, "source" ) ||
		is_word( pzWord, "source-directory" ) || ( pzWord != NULL && strncmp( pzWord, "allow-", 6 ) == 0 ) );
}

static int is_auto( const char *pzWord )
{
	return( is_word( pzWord, "auto" ) || is_word( pzWord, "allow-hotplug" ) );
}

/* A mask, or a number of bits */
static void read_mask( const char *pzText, struct in_addr *psMask )
{
	char *pzEnd;
	const long nBits = strtol( pzText, &pzEnd, 10 );

	if ( *pzText != '\0' && *pzEnd == '\0' && nBits >= 1 && nBits <= 32 )
	{
		psMask->s_addr = htonl( 0xffffffffu << ( 32 - nBits ) );
	}
	else
	{
		inet_pton( AF_INET, pzText, psMask );
	}
}

void read_card( const char *pzName, struct card_settings *psCard )
{
	FILE *psFile = fopen( INTERFACES, "re" );
	char zLine[256];
	int bOwn = 0;

	memset( psCard, 0, sizeof( *psCard ) );
	snprintf( psCard->c_zName, sizeof( psCard->c_zName ), "%s", pzName );
	psCard->c_bDhcp = 1;
	while ( psFile != NULL && fgets( zLine, sizeof( zLine ), psFile ) != NULL )
	{
		char *pzRest;
		const char *pzWord = strtok_r( zLine, BLANKS, &pzRest );
		char *pzValue;

		if ( is_auto( pzWord ) )
		{
			while ( ( pzWord = strtok_r( NULL, BLANKS, &pzRest ) ) != NULL )
			{
				psCard->c_bUsed |= strcmp( pzWord, pzName ) == 0;
			}
			bOwn = 0;
		}
		else if ( is_word( pzWord, "iface" ) )
		{
			bOwn = is_word( strtok_r( NULL, BLANKS, &pzRest ), pzName ) && is_word( strtok_r( NULL, BLANKS, &pzRest ), "inet" );
			if ( bOwn )
			{
				psCard->c_bDhcp = is_word( strtok_r( NULL, BLANKS, &pzRest ), "dhcp" );
			}
		}
		else if ( is_part( pzWord ) )
		{
			bOwn = 0;
		}
		else if ( bOwn && pzWord != NULL && ( pzValue = strtok_r( NULL, BLANKS, &pzRest ) ) != NULL )
		{
			if ( strcmp( pzWord, "address" ) == 0 )
			{
				char *pzBits = strchr( pzValue, '/' );

				if ( pzBits != NULL )
				{
					*pzBits = '\0';
					read_mask( pzBits + 1, &psCard->c_sMask );
				}
				inet_pton( AF_INET, pzValue, &psCard->c_sAddress );
			}
			else if ( strcmp( pzWord, "netmask" ) == 0 )
			{
				read_mask( pzValue, &psCard->c_sMask );
			}
			else if ( strcmp( pzWord, "gateway" ) == 0 )
			{
				inet_pton( AF_INET, pzValue, &psCard->c_sGateway );
			}
		}
	}
	if ( psFile != NULL )
	{
		fclose( psFile );
	}
}

int get_used_card( int nIndex, char *pzName )
{
	FILE *psFile = fopen( INTERFACES, "re" );
	char zLine[256];
	int bFound = 0;

	while ( !bFound && psFile != NULL && fgets( zLine, sizeof( zLine ), psFile ) != NULL )
	{
		char *pzRest;
		const char *pzWord = strtok_r( zLine, BLANKS, &pzRest );

		if ( !is_auto( pzWord ) )
		{
			continue;
		}
		while ( !bFound && ( pzWord = strtok_r( NULL, BLANKS, &pzRest ) ) != NULL )
		{
			if ( strlen( pzWord ) < IFNAMSIZ && nIndex-- == 0 )
			{
				strcpy( pzName, pzWord );
				bFound = 1;
			}
		}
	}
	if ( psFile != NULL )
	{
		fclose( psFile );
	}
	return( bFound );
}

/* An address that a computer can have in the network of the mask */
static int is_host( uint32_t nAddress, uint32_t nMask )
{
	return( ( nAddress & ~nMask ) != 0 && ( nAddress | nMask ) != 0xffffffffu );
}

int check_card( const struct card_settings *psCard )
{
	const uint32_t nAddress = ntohl( psCard->c_sAddress.s_addr );
	const uint32_t nMask = ntohl( psCard->c_sMask.s_addr );
	const uint32_t nGateway = ntohl( psCard->c_sGateway.s_addr );

	if ( psCard->c_bDhcp )
	{
		return( 0 );
	}
	/* the bits of the mask are its first ones */
	if ( nMask == 0 || ( ~nMask & ( ~nMask + 1 ) ) != 0 )
	{
		return( WRONG_MASK );
	}
	/* 0, 127 and those from 224 on are for other uses */
	if ( !is_host( nAddress, nMask ) || nAddress >> 24 == 0 || nAddress >> 24 == 127 || nAddress >> 24 >= 224 )
	{
		return( WRONG_ADDRESS );
	}
	if ( nGateway != 0 && ( ( nGateway ^ nAddress ) & nMask || nGateway == nAddress || !is_host( nGateway, nMask ) ) )
	{
		return( WRONG_GATEWAY );
	}
	return( 0 );
}

struct change
{
	const struct card_settings *c_psCard;
	int c_bOwn;			/* in the card's old part */
	int c_bWritten;
};

static void write_part( FILE *psFile, struct change *psChange )
{
	const struct card_settings *psCard = psChange->c_psCard;
	const struct { const char *pzWord; const struct in_addr *psAddress; } asLines[] =
	{
		{ "address", &psCard->c_sAddress }, { "netmask", &psCard->c_sMask }, { "gateway", &psCard->c_sGateway }
	};
	char zText[INET_ADDRSTRLEN];
	int i;

	if ( psChange->c_bWritten )
	{
		return;
	}
	psChange->c_bWritten = 1;
	if ( psCard->c_bUsed )
	{
		fprintf( psFile, "auto %s\n", psCard->c_zName );
	}
	fprintf( psFile, "iface %s inet %s\n", psCard->c_zName, psCard->c_bDhcp ? "dhcp" : "static" );
	for ( i = 0; i < 3 && !psCard->c_bDhcp; ++i )
	{
		if ( asLines[i].psAddress->s_addr != 0 )
		{
			fprintf( psFile, "\t%s %s\n", asLines[i].pzWord, inet_ntop( AF_INET, asLines[i].psAddress, zText, sizeof( zText ) ) );
		}
	}
}

/* The new part comes where the old one was, or at the end. The card's name
 * goes from the other lines with "auto". */
static void write_line( FILE *psFile, char *pzLine, void *pArgument )
{
	struct change *psChange = pArgument;
	const char *pzName = psChange->c_psCard->c_zName;
	char zWords[256];
	char *pzRest;
	const char *pzWord;

	if ( pzLine == NULL )
	{
		if ( !psChange->c_bWritten )
		{
			fprintf( psFile, "\n" );
			write_part( psFile, psChange );
		}
		return;
	}
	snprintf( zWords, sizeof( zWords ), "%s", pzLine );
	pzWord = strtok_r( zWords, BLANKS, &pzRest );
	if ( is_auto( pzWord ) )
	{
		int bNamed = 0;
		int nOthers = 0;

		psChange->c_bOwn = 0;
		while ( ( pzWord = strtok_r( NULL, BLANKS, &pzRest ) ) != NULL )
		{
			bNamed |= strcmp( pzWord, pzName ) == 0;
			nOthers += strcmp( pzWord, pzName ) != 0;
		}
		if ( bNamed && nOthers > 0 )
		{
			snprintf( zWords, sizeof( zWords ), "%s", pzLine );
			fprintf( psFile, "%s", strtok_r( zWords, BLANKS, &pzRest ) );
			while ( ( pzWord = strtok_r( NULL, BLANKS, &pzRest ) ) != NULL )
			{
				if ( strcmp( pzWord, pzName ) != 0 )
				{
					fprintf( psFile, " %s", pzWord );
				}
			}
			fprintf( psFile, "\n" );
		}
		if ( bNamed )
		{
			return;
		}
	}
	else if ( is_word( pzWord, "iface" ) )
	{
		psChange->c_bOwn = is_word( strtok_r( NULL, BLANKS, &pzRest ), pzName ) && is_word( strtok_r( NULL, BLANKS, &pzRest ), "inet" );
		if ( psChange->c_bOwn )
		{
			write_part( psFile, psChange );
			return;
		}
	}
	else if ( is_part( pzWord ) )
	{
		psChange->c_bOwn = 0;
	}
	if ( !psChange->c_bOwn || !( is_word( pzWord, "address" ) || is_word( pzWord, "netmask" ) || is_word( pzWord, "gateway" ) ) )
	{
		fprintf( psFile, "%s\n", pzLine );
	}
}

int write_card( const struct card_settings *psCard )
{
	struct change sChange = { .c_psCard = psCard };

	return( rewrite_file( INTERFACES, 0644, write_line, &sChange ) );
}
