/*
 * index: the indexes of a volume, /bin/index.
 *
 *   index ls VOLUME                lists them: name and type
 *   index create VOLUME NAME TYPE  makes the index of the attribute NAME
 *   index rm VOLUME NAME           removes it
 *
 * VOLUME is any path on the volume. TYPE is int32, int64, float, double or
 * string. An index holds the values of its attribute that were written
 * while it was there, and is what a query looks in.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <syllable/filesystem.h>

static const char *const g_apzTypes[ATTR_TYPE_COUNT] = { "raw", "int32", "int64", "float", "double", "string" };

static int failed( const char *pzVolume, const char *pzWhat )
{
	fprintf( stderr, "index: %s: %s: %s\n", pzVolume, pzWhat, strerror( errno ) );
	return( 1 );
}

static int list( const char *pzVolume )
{
	char zNames[4096];
	int nSize = list_indexes( pzVolume, zNames, sizeof( zNames ) );
	char *pzName;

	if ( nSize < 0 )
	{
		return( failed( pzVolume, "cannot list the indexes" ) );
	}
	for ( pzName = zNames; pzName < zNames + nSize; pzName += strlen( pzName ) + 1 )
	{
		struct attr_info sInfo;

		if ( stat_index( pzVolume, pzName, &sInfo ) < 0 )
		{
			return( failed( pzVolume, pzName ) );
		}
		printf( "%s %s\n", pzName, ( sInfo.ai_type >= 0 && sInfo.ai_type < ATTR_TYPE_COUNT ) ? g_apzTypes[sInfo.ai_type] : "?" );
	}
	return( 0 );
}

int main( int argc, char **argv )
{
	if ( argc == 3 && strcmp( argv[1], "ls" ) == 0 )
	{
		return( list( argv[2] ) );
	}
	if ( argc == 5 && strcmp( argv[1], "create" ) == 0 )
	{
		int nType;

		for ( nType = 1; nType < ATTR_TYPE_COUNT && strcmp( argv[4], g_apzTypes[nType] ) != 0; ++nType )
		{
		}
		if ( nType == ATTR_TYPE_COUNT )
		{
			fprintf( stderr, "index: %s is no type: int32, int64, float, double or string\n", argv[4] );
			return( 2 );
		}
		return( ( create_index( argv[2], argv[3], nType ) < 0 ) ? failed( argv[2], argv[3] ) : 0 );
	}
	if ( argc == 4 && strcmp( argv[1], "rm" ) == 0 )
	{
		return( ( remove_index( argv[2], argv[3] ) < 0 ) ? failed( argv[2], argv[3] ) : 0 );
	}
	fprintf( stderr, "usage: index ls VOLUME\n       index create VOLUME NAME TYPE\n       index rm VOLUME NAME\n" );
	return( 2 );
}
