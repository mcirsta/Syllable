/* Time the installed JPEG library and the server's non-opaque operations.
 * One binary serves both profiles. Match batch sizes across comparisons. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <jpeglib.h>
#include <gui/bitmap.h>
#include <gui/view.h>
#include <util/application.h>

using namespace os;

static double now()
{
	timespec ts;
	clock_gettime( CLOCK_MONOTONIC, &ts );
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static const int W = 256, H = 192;
static unsigned char pixels[H][W * 3];

static void encode( unsigned char **data, unsigned long *size )
{
	jpeg_compress_struct c;
	jpeg_error_mgr error;
	c.err = jpeg_std_error( &error );
	jpeg_create_compress( &c );
	jpeg_mem_dest( &c, data, size );
	c.image_width = W;
	c.image_height = H;
	c.input_components = 3;
	c.in_color_space = JCS_RGB;
	jpeg_set_defaults( &c );
	jpeg_start_compress( &c, TRUE );
	while( c.next_scanline < H )
	{
		JSAMPROW row = pixels[c.next_scanline];
		jpeg_write_scanlines( &c, &row, 1 );
	}
	jpeg_finish_compress( &c );
	jpeg_destroy_compress( &c );
}

static void decode( unsigned char *data, unsigned long size )
{
	jpeg_decompress_struct c;
	jpeg_error_mgr error;
	c.err = jpeg_std_error( &error );
	jpeg_create_decompress( &c );
	jpeg_mem_src( &c, data, size );
	jpeg_read_header( &c, TRUE );
	jpeg_start_decompress( &c );
	unsigned char buffer[W * 3];
	JSAMPROW row = buffer;
	while( c.output_scanline < H )
		jpeg_read_scanlines( &c, &row, 1 );
	jpeg_finish_decompress( &c );
	jpeg_destroy_decompress( &c );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	int scale = argc == 2 && !strcmp( argv[1], "long" ) ? 20 : 1;
	for( int y = 0; y < H; ++y )
		for( int x = 0; x < W * 3; ++x )
			pixels[y][x] = x * 7 + y * 13 + ( x ^ y );
	new Application( "application/x-vnd.syllable-simdbench" );
	Bitmap target( W, H, CS_RGB32, Bitmap::ACCEPT_VIEWS );
	Bitmap source( W, H, CS_RGB16 );
	Bitmap alpha( W, H, CS_RGBA32 );
	Bitmap reduced( W, H, CS_RGB16, Bitmap::ACCEPT_VIEWS );
	// Keep the last row away from the boundary on pre-fix comparison images.
	Bitmap full( W, H + 1, CS_RGB32 );
	View *convert = new View( reduced.GetBounds(), "convert" );
	reduced.AddChild( convert );
	reduced.Sync();
	memcpy( source.LockRaster(), pixels, W * H * 2 );
	source.UnlockRaster();
	uint8_t *p = alpha.LockRaster();
	for( int i = 0; i < W * H * 4; ++i )
		p[i] = i * 19;
	memcpy( full.LockRaster(), p, W * H * 4 );
	full.UnlockRaster();
	alpha.UnlockRaster();
	Rect rect = target.GetBounds();
	View *view = new View( rect, "target" );
	target.AddChild( view );
	target.Sync();
	for( int i = 0; i < 8; ++i )
	{
		unsigned char *data = NULL;
		unsigned long size = 0;
		double start = now();
		for( int j = 0; j < 12 * scale; ++j )
		{
			free( data );
			data = NULL;
			size = 0;
			encode( &data, &size );
		}
		double enc = now();
		for( int j = 0; j < 12 * scale; ++j )
			decode( data, size );
		double dec = now();
		free( data );
		view->SetDrawingMode( DM_COPY );
		for( int j = 0; j < 64 * scale; ++j )
			view->DrawBitmap( &source, rect, rect );
		target.Sync();
		double rgb = now();
		view->SetDrawingMode( DM_BLEND );
		for( int j = 0; j < 32 * scale; ++j )
			view->FillRect( rect, Color32_s( 24, 132, 90, 127 ) );
		target.Sync();
		double fill = now();
		for( int j = 0; j < 32 * scale; ++j )
			view->DrawBitmap( &alpha, rect, rect );
		target.Sync();
		double blit = now();
		view->SetDrawingMode( DM_OVER );
		for( int j = 0; j < 800 * scale; ++j )
			view->DrawString( Point( 3, 32 ), "Syllable abcdef 0123456789" );
		target.Sync();
		double glyph = now();
		for( int j = 0; j < 64 * scale; ++j )
			convert->DrawBitmap( &full, rect, rect );
		reduced.Sync();
		double pack = now();
		printf( "simd %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n", i, enc - start, dec - enc,
		        rgb - dec, fill - rgb, blit - fill, glyph - blit, pack - glyph );
	}
	_exit( 0 );
}
