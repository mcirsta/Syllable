/*
 * attr: the attributes of a file with their types, /bin/attr.
 *
 *   attr FILE                  lists them: name, type, size and value
 *   attr FILE NAME TYPE VALUE  writes one
 *
 * TYPE is raw, int32, int64, float, double or string. getfattr and setfattr
 * read, write and remove attributes too, as bytes: they keep the type of an
 * attribute that is there and do not show it.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/xattr.h>
#include <syllable/filesystem.h>

static const char *const g_apzTypes[ATTR_TYPE_COUNT] = { "raw", "int32", "int64", "float", "double", "string" };

static int failed( const char *pzFile, const char *pzWhat )
{
	fprintf( stderr, "attr: %s: %s: %s\n", pzFile, pzWhat, strerror( errno ) );
	return( 1 );
}

static int list( int nFile, const char *pzFile )
{
	char zNames[4096];
	union
	{
		char z[256];
		int32_t n32;
		int64_t n64;
		float v;
		double vDouble;
	} u;
	ssize_t nSize = flistxattr( nFile, zNames, sizeof( zNames ) );
	char *pzName;

	if ( nSize < 0 )
	{
		return( failed( pzFile, "cannot list the attributes" ) );
	}
	for ( pzName = zNames; pzName < zNames + nSize; pzName += strlen( pzName ) + 1 )
	{
		struct attr_info sInfo;
		ssize_t nLen;

		/* "user." is Linux's name for the only kind there is */
		if ( stat_attr( nFile, pzName + 5, &sInfo ) < 0 )
		{
			return( failed( pzFile, pzName + 5 ) );
		}
		printf( "%s %s %lld", pzName + 5, ( sInfo.ai_type >= 0 && sInfo.ai_type < ATTR_TYPE_COUNT ) ? g_apzTypes[sInfo.ai_type] : "?", ( long long )sInfo.ai_size );
		nLen = ( sInfo.ai_size < sizeof( u ) ) ? fgetxattr( nFile, pzName, &u, sizeof( u ) - 1 ) : -1;
		if ( nLen >= 0 )
		{
			u.z[nLen] = '\0';
			switch ( sInfo.ai_type )
			{
			case ATTR_TYPE_INT32:
				printf( " %d", ( int )u.n32 );
				break;
			case ATTR_TYPE_INT64:
				printf( " %lld", ( long long )u.n64 );
				break;
			case ATTR_TYPE_FLOAT:
				printf( " %g", u.v );
				break;
			case ATTR_TYPE_DOUBLE:
				printf( " %g", u.vDouble );
				break;
			case ATTR_TYPE_STRING:
				printf( " %s", u.z );
				break;
			}
		}
		putchar( '\n' );
	}
	return( 0 );
}

static int set( int nFile, const char *pzFile, const char *pzName, const char *pzType, const char *pzValue )
{
	int32_t n32 = strtol( pzValue, NULL, 0 );
	int64_t n64 = strtoll( pzValue, NULL, 0 );
	float v = strtof( pzValue, NULL );
	double vDouble = strtod( pzValue, NULL );
	const void *apValues[ATTR_TYPE_COUNT] = { pzValue, &n32, &n64, &v, &vDouble, pzValue };
	const size_t anSizes[ATTR_TYPE_COUNT] = { strlen( pzValue ), 4, 8, 4, 8, strlen( pzValue ) };
	int nType;

	for ( nType = 0; nType < ATTR_TYPE_COUNT && strcmp( pzType, g_apzTypes[nType] ) != 0; ++nType )
	{
	}
	if ( nType == ATTR_TYPE_COUNT )
	{
		fprintf( stderr, "attr: %s is no type: raw, int32, int64, float, double or string\n", pzType );
		return( 2 );
	}
	if ( write_attr( nFile, pzName, nType, apValues[nType], anSizes[nType] ) < 0 )
	{
		return( failed( pzFile, pzName ) );
	}
	return( 0 );
}

int main( int argc, char **argv )
{
	int nFile;
	int nResult;

	if ( argc != 2 && argc != 5 )
	{
		fprintf( stderr, "usage: attr FILE [NAME TYPE VALUE]\n" );
		return( 2 );
	}
	nFile = open( argv[1], O_RDONLY );
	if ( nFile < 0 )
	{
		return( failed( argv[1], "cannot open" ) );
	}
	nResult = ( argc == 2 ) ? list( nFile, argv[1] ) : set( nFile, argv[1], argv[2], argv[3], argv[4] );
	close( nFile );
	return( nResult );
}
