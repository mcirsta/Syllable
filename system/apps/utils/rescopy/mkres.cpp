/*
 *  mkres - puts files together as the resources of a program
 *
 *	mkres ARCHIVE [NAME=]FILE...
 *
 *  writes the archive that os::Resources reads: the icon of a program, the
 *  catalogs of its strings. The build then makes it the section .aresources
 *  of the program, with objcopy:
 *
 *	objcopy --add-section .aresources=ARCHIVE PROGRAM
 *
 *  which rescopy does on Syllable itself. A resource without a name has that
 *  of its file. mkres is used while the system is built, so it needs nothing
 *  of Syllable.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

/* the format (libsyllable/util/resources.cpp, include/util/resources.h) */
#define RES_MAGIC	0x3020c49b
#define RES_VERSION	1
#define RES_HDR_SIZE	20	/* magic, version, the size of it all in 64 bits, count */
#define RES_TYPE	"application/octet-stream"

static std::string Int( uint64_t nValue, int nBytes )
{
	std::string cBytes;

	for( int i = 0; i < nBytes; i++ )
	{
		cBytes += char( ( nValue >> ( 8 * i ) ) & 0xff );
	}
	return ( cBytes );
}

/* a string with its length in one byte before it */
static std::string Name( const std::string & cName )
{
	return ( Int( cName.size(), 1 ) + cName );
}

int main( int argc, char **argv )
{
	std::string cResources;

	if( argc < 3 )
	{
		fprintf( stderr, "Usage: mkres ARCHIVE [NAME=]FILE...\n" );
		return ( 1 );
	}
	for( int i = 2; i < argc; i++ )
	{
		std::string cPath = argv[i];
		std::string cName;
		size_t nEqual = cPath.find( '=' );

		if( nEqual != std::string::npos )
		{
			cName = cPath.substr( 0, nEqual );
			cPath.erase( 0, nEqual + 1 );
		}
		else
		{
			cName = cPath.substr( cPath.rfind( '/' ) + 1 );
		}
		if( cName.empty() || cName.size() > 255 )
		{
			fprintf( stderr, "mkres: %s: not a name for a resource\n", argv[i] );
			return ( 1 );
		}

		std::ifstream cFile( cPath, std::ios::binary );
		std::string cData{ std::istreambuf_iterator<char>( cFile ), std::istreambuf_iterator<char>() };

		if( !cFile )
		{
			fprintf( stderr, "mkres: %s: cannot be read\n", cPath.c_str() );
			return ( 1 );
		}
		cResources += Int( cData.size(), 4 ) + Name( cName ) + Name( RES_TYPE ) + cData;
	}

	std::ofstream cArchive( argv[1], std::ios::binary );

	cArchive << Int( RES_MAGIC, 4 ) << Int( RES_VERSION, 4 ) << Int( RES_HDR_SIZE + cResources.size(), 8 ) << Int( argc - 2, 4 ) << cResources;
	cArchive.close();
	if( !cArchive )
	{
		fprintf( stderr, "mkres: %s: cannot be written\n", argv[1] );
		return ( 1 );
	}
	return ( 0 );
}
