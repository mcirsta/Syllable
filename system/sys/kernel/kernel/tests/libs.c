/* zlib, libpng and FreeType, built against our musl (SYLLABLE_LIBS_SOURCE,
 * tools/fetch-libs.sh): data through zlib and back, a picture through
 * libpng and back, and FreeType started. FreeType reads no font here: the
 * image has none yet.
 */
#include <stdio.h>
#include <string.h>

#include <zlib.h>
#include <png.h>
#include <ft2build.h>
#include FT_FREETYPE_H

static int test_zlib( void )
{
	static const char zText[] = "Syllable Syllable Syllable Syllable Syllable Syllable";
	unsigned char anPacked[256];
	char zBack[sizeof( zText )];
	uLongf nPacked = sizeof( anPacked );
	uLongf nBack = sizeof( zBack );

	if ( compress( anPacked, &nPacked, ( const Bytef * )zText, sizeof( zText ) ) != Z_OK ||
	     uncompress( ( Bytef * )zBack, &nBack, anPacked, nPacked ) != Z_OK )
	{
		printf( "zlib failed\n" );
		return 1;
	}
	printf( "zlib %s: %d bytes packed smaller %d, back the same %d\n", zlibVersion(), ( int )sizeof( zText ),
		nPacked < sizeof( zText ), nBack == sizeof( zText ) && memcmp( zText, zBack, nBack ) == 0 );
	return 0;
}

static int test_png( void )
{
	enum { WIDTH = 16, HEIGHT = 8 };
	unsigned char anPixels[WIDTH * HEIGHT * 4];
	unsigned char anBack[WIDTH * HEIGHT * 4];
	unsigned char anFile[4096];
	png_alloc_size_t nSize = sizeof( anFile );
	png_image sImage;
	int i;

	for ( i = 0; i < WIDTH * HEIGHT * 4; ++i )
	{
		anPixels[i] = ( unsigned char )( i * 7 );
	}
	memset( &sImage, 0, sizeof( sImage ) );
	sImage.version = PNG_IMAGE_VERSION;
	sImage.width = WIDTH;
	sImage.height = HEIGHT;
	sImage.format = PNG_FORMAT_RGBA;
	if ( png_image_write_to_memory( &sImage, anFile, &nSize, 0, anPixels, 0, NULL ) == 0 )
	{
		printf( "png write: %s\n", sImage.message );
		return 1;
	}
	memset( &sImage, 0, sizeof( sImage ) );
	sImage.version = PNG_IMAGE_VERSION;
	if ( png_image_begin_read_from_memory( &sImage, anFile, nSize ) == 0 )
	{
		printf( "png read: %s\n", sImage.message );
		return 1;
	}
	sImage.format = PNG_FORMAT_RGBA;
	if ( png_image_finish_read( &sImage, NULL, anBack, 0, NULL ) == 0 )
	{
		printf( "png read: %s\n", sImage.message );
		return 1;
	}
	printf( "libpng %s: a picture of %ux%u, the file starts right %d, back the same %d\n", png_get_libpng_ver( NULL ),
		sImage.width, sImage.height, memcmp( anFile, "\x89PNG", 4 ) == 0, memcmp( anPixels, anBack, sizeof( anBack ) ) == 0 );
	return 0;
}

static int test_freetype( void )
{
	static const unsigned char anNotAFont[64] = "not a font";
	FT_Library hLibrary;
	FT_Face hFace;
	FT_Int nMajor, nMinor, nPatch;
	FT_Error nError;

	if ( FT_Init_FreeType( &hLibrary ) != 0 )
	{
		printf( "FreeType did not start\n" );
		return 1;
	}
	FT_Library_Version( hLibrary, &nMajor, &nMinor, &nPatch );
	nError = FT_New_Memory_Face( hLibrary, anNotAFont, sizeof( anNotAFont ), 0, &hFace );
	/* which error depends on the drivers: 2.15.0 gives
	   Invalid_Stream_Operation for these bytes, on Linux too */
	printf( "FreeType %d.%d.%d: started, what is not a font refused %d\n", nMajor, nMinor, nPatch, nError != 0 );
	FT_Done_FreeType( hLibrary );
	return 0;
}

int main( void )
{
	return test_zlib() | test_png() | test_freetype();
}
