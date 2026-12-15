/*
 *  catcomp - compiles the strings of a program, NAME.cd, for os::Catalog
 *
 *	catcomp [-h HEADER] -o CATALOG NAME.cd
 *
 *  writes the catalog, and with -h the header that gives the strings their
 *  names in the program: ID_NAME is a string's number, NAME the string in
 *  the user's language, through os::LString. It is used while the system is
 *  built, so it needs nothing of Syllable.
 *
 *  A line of NAME.cd is
 *
 *	NAME[=NUMBER]	text
 *
 *  and the numbers go on by one from the last one given. \n and \t in the
 *  text are a new line and a tab, a \ before anything else gives that
 *  character. A line that starts with '/' is a comment.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>

/* the format that os::Catalog reads (libsyllable/util/catalog.cpp) */
#define CATALOG_MAGIC		0x0CA7A106
#define CATALOG_VERSION		2
#define CATALOG_HEADER_SIZE	24

struct Entry
{
	std::string m_cName;
	std::string m_cText;
};

static const char *g_pzSource;
static int g_nLine;

static void Fail( const std::string & cWhat )
{
	fprintf( stderr, "%s:%d: %s\n", g_pzSource, g_nLine, cWhat.c_str() );
	exit( 1 );
}

static bool IsBlank( char c )
{
	return ( c == ' ' || c == '\t' || c == '\r' );
}

static std::map<uint32_t, Entry> ReadSource()
{
	std::map<uint32_t, Entry> cStrings;
	std::ifstream cFile( g_pzSource );
	std::string cLine;
	uint32_t nID = 0;

	if( !cFile )
	{
		Fail( "cannot be opened" );
	}
	while( std::getline( cFile, cLine ) )
	{
		Entry sEntry;
		size_t i = 0;

		g_nLine++;
		while( !cLine.empty() && cLine.back() == '\r' )
		{
			cLine.pop_back();
		}
		while( i < cLine.size() && IsBlank( cLine[i] ) )
		{
			i++;
		}
		if( i == cLine.size() || cLine[i] == '/' )
		{
			continue;
		}
		while( i < cLine.size() && !IsBlank( cLine[i] ) && cLine[i] != '=' )
		{
			sEntry.m_cName += cLine[i++];
		}
		while( i < cLine.size() && IsBlank( cLine[i] ) )
		{
			i++;
		}
		if( i < cLine.size() && cLine[i] == '=' )
		{
			size_t nDigits;

			i++;
			while( i < cLine.size() && IsBlank( cLine[i] ) )
			{
				i++;
			}
			nDigits = strspn( cLine.c_str() + i, "0123456789" );
			if( nDigits == 0 )
			{
				Fail( "no number after the '='" );
			}
			nID = strtoul( cLine.c_str() + i, NULL, 10 );
			i += nDigits;
			while( i < cLine.size() && IsBlank( cLine[i] ) )
			{
				i++;
			}
		}
		if( i == cLine.size() )
		{
			Fail( sEntry.m_cName + " has no text" );
		}
		for( ; i < cLine.size(); i++ )
		{
			if( cLine[i] == '\\' && i + 1 < cLine.size() )
			{
				i++;
				sEntry.m_cText += cLine[i] == 'n' ? '\n' : cLine[i] == 't' ? '\t' : cLine[i];
			}
			else
			{
				sEntry.m_cText += cLine[i];
			}
		}
		if( !cStrings.emplace( nID, sEntry ).second )
		{
			Fail( sEntry.m_cName + " has the number of " + cStrings[nID].m_cName );
		}
		nID++;
	}
	return ( cStrings );
}

static void PutInt( std::ostream & cFile, uint32_t nValue )
{
	for( int i = 0; i < 4; i++ )
	{
		cFile.put( ( nValue >> ( 8 * i ) ) & 0xff );
	}
}

static void WriteCatalog( const char *pzPath, const std::map<uint32_t, Entry> &cStrings )
{
	std::ofstream cFile( pzPath, std::ios::binary );

	PutInt( cFile, CATALOG_MAGIC );
	PutInt( cFile, CATALOG_VERSION );
	PutInt( cFile, CATALOG_HEADER_SIZE );
	PutInt( cFile, cStrings.size() );
	PutInt( cFile, 0 );	/* names and comments, which only an editor of catalogs wants */
	PutInt( cFile, 0 );
	for( const auto &[nID, sEntry] : cStrings )
	{
		PutInt( cFile, nID );
		PutInt( cFile, sEntry.m_cText.size() + 1 );
		cFile.write( sEntry.m_cText.c_str(), sEntry.m_cText.size() + 1 );
	}
	cFile.close();
	if( !cFile )
	{
		fprintf( stderr, "%s: cannot be written\n", pzPath );
		exit( 1 );
	}
}

static void WriteHeader( const char *pzPath, const std::map<uint32_t, Entry> &cStrings )
{
	std::ofstream cFile( pzPath );

	cFile << "/* made by catcomp from " << g_pzSource << " */\n#pragma once\n#include <util/catalog.h>\n";
	cFile << "#ifndef CATALOG_NO_IDS\n";
	for( const auto &[nID, sEntry] : cStrings )
	{
		cFile << "#define ID_" << sEntry.m_cName << " " << nID << "\n";
	}
	cFile << "#endif\n#ifndef CATALOG_NO_LSTRINGS\n";
	for( const auto &[nID, sEntry] : cStrings )
	{
		cFile << "#define " << sEntry.m_cName << " os::LString( " << nID << " )\n";
	}
	cFile << "#endif\n";
	cFile.close();
	if( !cFile )
	{
		fprintf( stderr, "%s: cannot be written\n", pzPath );
		exit( 1 );
	}
}

int main( int argc, char **argv )
{
	const char *pzHeader = NULL;
	const char *pzCatalog = NULL;

	for( int i = 1; i < argc; i++ )
	{
		if( strcmp( argv[i], "-h" ) == 0 && i + 1 < argc )
		{
			pzHeader = argv[++i];
		}
		else if( strcmp( argv[i], "-o" ) == 0 && i + 1 < argc )
		{
			pzCatalog = argv[++i];
		}
		else
		{
			g_pzSource = argv[i];
		}
	}
	if( g_pzSource == NULL || pzCatalog == NULL )
	{
		fprintf( stderr, "Usage: catcomp [-h HEADER] -o CATALOG NAME.cd\n" );
		return ( 1 );
	}

	std::map<uint32_t, Entry> cStrings = ReadSource();

	WriteCatalog( pzCatalog, cStrings );
	if( pzHeader != NULL )
	{
		WriteHeader( pzHeader, cStrings );
	}
	return ( 0 );
}
