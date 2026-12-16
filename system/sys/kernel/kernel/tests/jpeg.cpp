/* JPEG pictures, read by libsyllable's translator as a program reads them:
 * the test writes them itself, with libjpeg, and compares what comes back.
 * jpeg_test.sh runs it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include <translation/translator.h>

#include <jpeglib.h>

using namespace os;

typedef std::vector<uint8_t> Bytes;

/* The colour at a place: changes slowly, as JPEG keeps no hard edges. */
static void pixel( int x, int y, int nWidth, int nHeight, bool bGray, int *pnRed, int *pnGreen, int *pnBlue )
{
	*pnRed = 40 + 180 * x / nWidth;
	*pnGreen = bGray ? *pnRed : 40 + 180 * y / nHeight;
	*pnBlue = bGray ? *pnRed : 200 - 80 * x / nWidth - 80 * y / nHeight;
}

/* Writes such a picture. Of CMYK the way of Photoshop is written, the only
 * one that libjpeg marks: inverted, and with Adobe's marker. */
static Bytes write_jpeg( int nWidth, int nHeight, J_COLOR_SPACE eSpace, bool bProgressive, bool bAdobe = true )
{
	jpeg_compress_struct sInfo;
	jpeg_error_mgr sError;
	unsigned char *pBuffer = NULL;
	unsigned long nSize = 0;
	int nParts = eSpace == JCS_GRAYSCALE ? 1 : eSpace == JCS_CMYK ? 4 : 3;
	Bytes cRow( nWidth * nParts );

	sInfo.err = jpeg_std_error( &sError );
	jpeg_create_compress( &sInfo );
	jpeg_mem_dest( &sInfo, &pBuffer, &nSize );
	sInfo.image_width = nWidth;
	sInfo.image_height = nHeight;
	sInfo.input_components = nParts;
	sInfo.in_color_space = eSpace;
	jpeg_set_defaults( &sInfo );
	jpeg_set_quality( &sInfo, 95, TRUE );
	if( bProgressive )
	{
		jpeg_simple_progression( &sInfo );
	}
	sInfo.write_Adobe_marker = eSpace == JCS_CMYK && bAdobe;
	jpeg_start_compress( &sInfo, TRUE );
	for( int y = 0; y < nHeight; y++ )
	{
		for( int x = 0; x < nWidth; x++ )
		{
			int nRed, nGreen, nBlue;

			pixel( x, y, nWidth, nHeight, nParts == 1, &nRed, &nGreen, &nBlue );
			cRow[x * nParts] = nRed;
			if( nParts > 1 )
			{
				cRow[x * nParts + 1] = nGreen;
				cRow[x * nParts + 2] = nBlue;
			}
			if( nParts == 4 )
			{
				cRow[x * nParts + 3] = 255;
				for( int i = 0; !bAdobe && i < 4; i++ )
				{
					cRow[x * nParts + i] ^= 255;
				}
			}
		}
		JSAMPROW pRow = cRow.data();
		jpeg_write_scanlines( &sInfo, &pRow, 1 );
	}
	jpeg_finish_compress( &sInfo );
	jpeg_destroy_compress( &sInfo );

	Bytes cFile( pBuffer, pBuffer + nSize );
	free( pBuffer );
	return ( cFile );
}

/* Reads a picture that comes in pieces, and says how much of it is right. */
static void read_jpeg( const char *pzName, const Bytes & cFile, size_t nPiece, int nWidth, int nHeight, bool bGray = false )
{
	Translator *pcTrans = NULL;
	int nError = TranslatorFactory::GetDefaultFactory()->FindTranslator( "", TRANSLATOR_TYPE_IMAGE,
		cFile.data(), cFile.size(), &pcTrans );

	if( nError < 0 )
	{
		printf( "%s: no translator, %d\n", pzName, nError );
		return;
	}

	Bytes cOut;
	ssize_t nRead = 0;
	for( size_t i = 0; i <= cFile.size(); i += nPiece )
	{
		/* a last piece of nothing says that it was the last */
		size_t nLen = std::min( nPiece, cFile.size() - i );
		uint8_t aBuffer[1000];

		pcTrans->AddData( cFile.data() + i, nLen, nLen < nPiece );
		while( ( nRead = pcTrans->Read( aBuffer, sizeof( aBuffer ) ) ) > 0 )
		{
			cOut.insert( cOut.end(), aBuffer, aBuffer + nRead );
		}
	}
	delete pcTrans;

	size_t nHeaders = sizeof( BitmapHeader ) + sizeof( BitmapFrameHeader );
	if( cOut.size() < nHeaders )
	{
		printf( "%s: %s\n", pzName, nRead == Translator::ERR_INVALID_DATA ? "refused" : "no picture" );
		return;
	}
	BitmapHeader sHeader;
	memcpy( static_cast<void*>( &sHeader ), cOut.data(), sizeof( sHeader ) );
	int nRight = 0;
	for( int y = 0; y < nHeight; y++ )
	{
		for( int x = 0; x < nWidth; x++ )
		{
			size_t nPlace = nHeaders + ( y * nWidth + x ) * 4;
			int nRed, nGreen, nBlue;

			pixel( x, y, nWidth, nHeight, bGray, &nRed, &nGreen, &nBlue );
			if( nPlace + 4 <= cOut.size() && abs( cOut[nPlace] - nBlue ) < 12 && abs( cOut[nPlace + 1] - nGreen ) < 12 &&
				abs( cOut[nPlace + 2] - nRed ) < 12 && cOut[nPlace + 3] == 255 )
			{
				nRight++;
			}
		}
	}
	printf( "%s: %d x %d, %s, %s\n", pzName, sHeader.bh_bounds.Width() + 1, sHeader.bh_bounds.Height() + 1,
		cOut.size() == nHeaders + size_t( nWidth ) * nHeight * 4 ? "whole" : "not whole",
		nRight == nWidth * nHeight ? "right" : nRight > nWidth * nHeight / 4 ? "right in part" : "wrong" );
}

int main()
{
	setvbuf( stdout, NULL, _IOLBF, 0 );

	Bytes cColour = write_jpeg( 333, 217, JCS_RGB, false );
	Bytes cPasses = write_jpeg( 333, 217, JCS_RGB, true );

	read_jpeg( "colour", cColour, 8192, 333, 217 );
	read_jpeg( "in one piece", cColour, 1 << 20, 333, 217 );
	read_jpeg( "in pieces of 7", cColour, 7, 333, 217 );
	read_jpeg( "in passes", cPasses, 8192, 333, 217 );
	read_jpeg( "in passes, pieces of 7", cPasses, 7, 333, 217 );
	read_jpeg( "grey", write_jpeg( 100, 50, JCS_GRAYSCALE, false ), 8192, 100, 50, true );
	read_jpeg( "cmyk", write_jpeg( 100, 50, JCS_CMYK, false ), 8192, 100, 50 );
	read_jpeg( "cmyk, not inverted", write_jpeg( 100, 50, JCS_CMYK, false, false ), 8192, 100, 50 );
	read_jpeg( "one pixel", write_jpeg( 1, 1, JCS_RGB, false ), 8192, 1, 1 );

	/* 100 bytes of a comment in pieces of 7: more is left out than is there */
	Bytes cComment = cColour;
	Bytes cMarker( 104, 'x' );
	cMarker[0] = 0xff;
	cMarker[1] = JPEG_COM;
	cMarker[2] = 0;
	cMarker[3] = 102;
	cComment.insert( cComment.begin() + 2, cMarker.begin(), cMarker.end() );
	read_jpeg( "with a comment", cComment, 7, 333, 217 );

	/* cut off in the middle, in the header, and after the first bytes */
	read_jpeg( "half", Bytes( cColour.begin(), cColour.begin() + cColour.size() / 2 ), 100, 333, 217 );
	read_jpeg( "half, in passes", Bytes( cPasses.begin(), cPasses.begin() + cPasses.size() / 2 ), 100, 333, 217 );
	read_jpeg( "header only", Bytes( cColour.begin(), cColour.begin() + 60 ), 7, 333, 217 );
	read_jpeg( "three bytes", Bytes( cColour.begin(), cColour.begin() + 3 ), 8192, 333, 217 );

	/* nonsense after the first bytes, and a text */
	Bytes cNonsense( 3000, 0x55 );
	std::copy( cColour.begin(), cColour.begin() + 3, cNonsense.begin() );
	read_jpeg( "nonsense", cNonsense, 100, 333, 217 );
	read_jpeg( "text", Bytes( 100, 'a' ), 100, 333, 217 );
	printf( "done\n" );
	return ( 0 );
}
