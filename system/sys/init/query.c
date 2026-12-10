/*
 * query: finds the files of a volume by their attributes, /bin/query.
 *
 *   query VOLUME EXPRESSION
 *
 * VOLUME is any path on the volume. EXPRESSION is terms joined with && and
 * ||, where && binds tighter and there are no brackets:
 *
 *   query /boot 'rating >= 4 && author == "Marius" || title == Hello'
 *
 * A term is an attribute, one of == != < <= > >= and a value. The value has
 * the type of the attribute's index when there is one; else a value in
 * quotes is a string, a whole number an int32, another number a double and
 * anything else a string. A term holds for attributes of that type only,
 * but that whole numbers are compared whatever their size.
 * Each run of terms joined with && needs one, not !=, with an index: the
 * files are taken from the index (see "index").
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syllable/filesystem.h>

typedef union
{
	int32_t n32;
	int64_t n64;
	float v;
	double vDouble;
} Number_u;

static struct query_term g_asTerms[QUERY_MAX_TERMS];
static Number_u g_auNumbers[QUERY_MAX_TERMS];

static int bad( const char *pzWhat, const char *pzWhere )
{
	fprintf( stderr, "query: %s at '%s'\n", pzWhat, pzWhere );
	return( -1 );
}

/* Splits the expression, which it changes, into g_asTerms. Returns their
 * number, or -1.
 */
static int parse( const char *pzVolume, char *pz )
{
	static const char *const apzOps[] = { "==", "!=", "<=", ">=", "<", ">", "=" };
	static const int anOps[] = { QUERY_EQ, QUERY_NE, QUERY_LE, QUERY_GE, QUERY_LT, QUERY_GT, QUERY_EQ };
	int nCount = 0;
	int bOr = 0;

	for ( ;; )
	{
		struct query_term *psTerm = &g_asTerms[nCount];
		Number_u *puNumber = &g_auNumbers[nCount];
		struct attr_info sInfo;
		char *pzName;
		char *pzValue;
		char *pzEnd;
		int bQuoted = 0;
		int i;

		if ( nCount == QUERY_MAX_TERMS )
		{
			return( bad( "too many terms", pz ) );
		}
		pz += strspn( pz, " \t" );
		pzName = pz;
		pz += strcspn( pz, " \t=!<>" );
		pzEnd = pz;
		pz += strspn( pz, " \t" );
		for ( i = 0; i < 7 && strncmp( pz, apzOps[i], strlen( apzOps[i] ) ) != 0; ++i )
		{
		}
		if ( pzEnd == pzName || i == 7 )
		{
			return( bad( "no attribute and operator", pzName ) );
		}
		pz += strlen( apzOps[i] );
		*pzEnd = '\0';
		pz += strspn( pz, " \t" );
		if ( *pz == '"' )
		{
			bQuoted = 1;
			pzValue = ++pz;
			pz += strcspn( pz, "\"" );
			if ( *pz != '"' )
			{
				return( bad( "no closing quote", pzValue ) );
			}
		}
		else
		{
			pzValue = pz;
			pz += strcspn( pz, " \t&|" );
			if ( pz == pzValue )
			{
				return( bad( "no value", pzName ) );
			}
		}
		pzEnd = pz;
		if ( *pz == '"' )
		{
			pz++;
		}
		pz += strspn( pz, " \t" );

		psTerm->qt_name = pzName;
		psTerm->qt_op = anOps[i];
		psTerm->qt_or = bOr;
		bOr = 0;
		if ( *pz != '\0' )
		{
			if ( strncmp( pz, "&&", 2 ) != 0 && strncmp( pz, "||", 2 ) != 0 )
			{
				return( bad( "no && or ||", pz ) );
			}
			bOr = ( *pz == '|' );
			pz += 2;
		}
		*pzEnd = '\0';

		/* the type: the index's, or what the value looks like */
		if ( stat_index( pzVolume, pzName, &sInfo ) == 0 )
		{
			psTerm->qt_type = sInfo.ai_type;
		}
		else if ( bQuoted )
		{
			psTerm->qt_type = ATTR_TYPE_STRING;
		}
		else
		{
			char *pzRest;

			strtol( pzValue, &pzRest, 0 );
			psTerm->qt_type = ATTR_TYPE_INT32;
			if ( *pzRest != '\0' )
			{
				strtod( pzValue, &pzRest );
				psTerm->qt_type = ( *pzRest == '\0' ) ? ATTR_TYPE_DOUBLE : ATTR_TYPE_STRING;
			}
		}
		psTerm->qt_value = puNumber;
		pzEnd = "";
		switch ( psTerm->qt_type )
		{
		case ATTR_TYPE_INT32:
			puNumber->n32 = strtol( pzValue, &pzEnd, 0 );
			psTerm->qt_size = 4;
			break;
		case ATTR_TYPE_INT64:
			puNumber->n64 = strtoll( pzValue, &pzEnd, 0 );
			psTerm->qt_size = 8;
			break;
		case ATTR_TYPE_FLOAT:
			puNumber->v = strtof( pzValue, &pzEnd );
			psTerm->qt_size = 4;
			break;
		case ATTR_TYPE_DOUBLE:
			puNumber->vDouble = strtod( pzValue, &pzEnd );
			psTerm->qt_size = 8;
			break;
		default:
			psTerm->qt_value = pzValue;
			psTerm->qt_size = strlen( pzValue );
			break;
		}
		if ( *pzEnd != '\0' )
		{
			return( bad( "not a number, which the attribute's index is of", pzValue ) );
		}
		nCount++;
		if ( *pz == '\0' && bOr == 0 && ( nCount == 0 || pz[-1] != '&' ) )
		{
			return( nCount );
		}
	}
}

int main( int argc, char **argv )
{
	static char zPaths[8192];
	struct query_cursor sCursor;
	int nCount;
	int nSize;

	if ( argc != 3 )
	{
		fprintf( stderr, "usage: query VOLUME 'ATTRIBUTE ==|!=|<|<=|>|>= VALUE [&& or || ...]'\n" );
		return( 2 );
	}
	nCount = parse( argv[1], argv[2] );
	if ( nCount < 0 )
	{
		return( 2 );
	}
	memset( &sCursor, 0, sizeof( sCursor ) );
	while ( ( nSize = query( argv[1], g_asTerms, nCount, &sCursor, zPaths, sizeof( zPaths ) ) ) > 0 )
	{
		char *pzPath;

		for ( pzPath = zPaths; pzPath < zPaths + nSize; pzPath += strlen( pzPath ) + 1 )
		{
			puts( pzPath );
		}
	}
	if ( nSize < 0 )
	{
		fprintf( stderr, "query: %s: %s\n", argv[1], ( errno == ENOENT ) ? "no term of a run joined with && has an index" : strerror( errno ) );
		return( 1 );
	}
	return( 0 );
}
