#include <initializer_list>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <syllable/sysinfo.h>
#include <gui/bitmap.h>
#include <gui/view.h>
#include <util/application.h>
#include "../../../appserver/appserver/server/pixels.h"

/* Exercise the server's dispatch and clipping through a shared bitmap.
 * The copy starts at a different offset on a narrower source. */
static bool checkServer()
{
	using namespace os;
	new Application( "application/x-vnd.syllable-renderer" );
	Bitmap target( 97, 9, CS_RGB32, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	Bitmap source( 65, 9, CS_RGB32 );
	View *view = new View( target.GetBounds(), "pixels" );
	target.AddChild( view );
	target.Sync();
	uint32_t expected[9][97];
	uint8_t *dst = target.LockRaster();
	uint8_t *src = source.LockRaster();
	memset( expected, 0x55, sizeof( expected ) );
	memset( dst, 0x55, 9 * target.GetBytesPerRow() );
	for( int y = 0; y < 9; ++y )
		for( int x = 0; x < 65; ++x )
			( ( uint32_t * )( src + y * source.GetBytesPerRow() ) )[x] = 0xff000000 + y * 100 + x;

	Color32_s color( 0x22, 0x44, 0x88, 0xff );
	view->FillRect( Rect( -7, 1, 21, 12 ), color );
	view->DrawBitmap( &source, Rect( 2, 1, 64, 7 ), Rect( 36, 0, 98, 6 ) );
	view->DrawBitmap( &target, Rect( 0, 0, 95, 8 ), Rect( 1, 0, 96, 8 ) );
	target.Sync();
	bool ok = true;
	for( int y = 0; y < 9; ++y )
	{
		if( y >= 1 )
			for( int x = 0; x <= 21; ++x )
				expected[y][x] = COL_TO_RGB32( color );
		if( y < 7 )
			for( int x = 36; x < 97; ++x )
				expected[y][x] = 0xff000000 + ( y + 1 ) * 100 + x - 34;
		memmove( expected[y] + 1, expected[y], 96 * 4 );
		if( memcmp( dst + y * target.GetBytesPerRow(), expected[y], sizeof( expected[y] ) ) )
			ok = false;
	}
	source.UnlockRaster();
	target.UnlockRaster();
	return ok;
}

/* Compare whole pages, including padding. Surround each with an
 * inaccessible page to catch reads and writes past the ends. */
static uint8_t *page()
{
	uint8_t *p = ( uint8_t * )mmap( NULL, 3 * 4096, PROT_NONE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0 );
	if( p == MAP_FAILED || mprotect( p + 4096, 4096, PROT_READ | PROT_WRITE ) )
		exit( 1 );
	return p + 4096;
}

static bool check( const pixels::Ops &ops )
{
	uint8_t *src = page();
	uint8_t *dst = page();
	uint8_t expected[4096];
	for( int i = 0; i < 4096; ++i )
		src[i] = ( i * 31 + i / 17 ) & 255;
	for( int w = 1; w <= 81; ++w )
	{
		const int bytes = w * 4;
		const int start = 4096 - 2 * 352 - bytes;
		memset( expected, 0xa5, sizeof( expected ) );
		memcpy( dst, expected, 4096 );
		uint32_t color = 0x7f1357ab;
		for( int y = 0; y < 3; ++y )
			for( int x = 0; x < w; ++x )
				memcpy( expected + start + y * 352 + 4 * x, &color, 4 );
		ops.fill( ( uint32_t * )( dst + start ), 352, w, 3, color );
		if( memcmp( dst, expected, 4096 ) )
			return false;

		/* Byte widths exercise the short tails of 8/16-bit copies too. */
		for( int y = 0; y < 3; ++y )
			memcpy( expected + start + y * 352, src + 4096 - w - ( 2 - y ) * 337, w );
		ops.copy( dst + start, 352, src + 4096 - w - 674, 337, w, 3 );
		if( memcmp( dst, expected, 4096 ) )
			return false;

		const int shifts[] = { 0, 1, 2, 4, 15, 16, 20, 384, 380, 388 };
		for( int length : { w, bytes } )
			for( int delta : shifts )
				for( int dir = 0; dir < 2; ++dir )
				{
					int a = dir ? 4096 - 2 * 384 - length : 0;
					int b = dir ? a - delta : delta;
					memcpy( dst, src, 4096 );
					memcpy( expected, src, 4096 );
					for( int y = 0; y < 3; ++y )
						memcpy( expected + b + y * 384, src + a + y * 384, length );
					ops.move( dst + b, dst + a, 384, length, 3 );
					if( memcmp( dst, expected, 4096 ) )
					{
						printf( "move failed: %d bytes, %d to %d\n", length, a, b );
						return false;
					}
				}
	}
	munmap( src - 4096, 3 * 4096 );
	munmap( dst - 4096, 3 * 4096 );
	return true;
}

static double now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

/* Time complete rectangles, including dispatch and row tails. Separate
 * buffers have different pitches. Round zero warms the caches. */
/* Every implementation goes through the same indirect calls. */
__attribute__((noipa))
static void bench( const char *name, const pixels::Ops &ops, int count )
{
	const int w = 512, h = 384, pitch = ( w + 16 ) * 4;
	uint8_t *src = new uint8_t[w * h * 4];
	uint8_t *dst = new uint8_t[pitch * ( h + 1 )];
	memset( src, 0x37, w * h * 4 );
	memset( dst, 0x19, pitch * ( h + 1 ) );
	for( int i = 0; i < 8; ++i )
	{
		double a = now();
		for( int j = 0; j < count; ++j )
			ops.fill( ( uint32_t * )dst, pitch, w, h, 0xff012345 + j );
		double b = now();
		for( int j = 0; j < count; ++j )
			ops.copy( dst, pitch, src, w * 4, w * 4, h );
		double c = now();
		for( int j = 0; j < count; ++j )
			ops.copy( dst + 4, pitch, src, w * 4, ( w - 1 ) * 4, h );
		double d = now();
		for( int j = 0; j < count; ++j )
			ops.move( dst + 4, dst, pitch, w * 4, h );
		double e = now();
		for( int j = 0; j < count; ++j )
			ops.move( dst + pitch, dst, pitch, w * 4, h );
		double f = now();
		printf( "pixels %s %d %.3f %.3f %.3f %.3f %.3f\n", name, i, b-a, c-b, d-c, e-d, f-e );
	}
	delete[] src;
	delete[] dst;
}

/* Plain C++ reference for the benchmark's whole-pixel rows. */
__attribute__((target("no-sse,no-sse2,no-mmx")))
static void scalarCopy( uint8_t *dst, int dp, const uint8_t *src, int sp, int bytes, int height )
{
	for( int y = 0; y < height; ++y )
		for( int x = 0; x < bytes; x += 4 )
			memcpy( dst + y * dp + x, src + y * sp + x, 4 );
}

__attribute__((target("no-sse,no-sse2,no-mmx")))
static void scalarMove( uint8_t *dst, uint8_t *src, int pitch, int bytes, int height )
{
	for( int i = 0; i < height; ++i )
		for( int x = 0; x < bytes; x += 4 )
		{
			int offset = dst > src ? ( height - i - 1 ) * pitch + bytes - x - 4 : i * pitch + x;
			memcpy( dst + offset, src + offset, 4 );
		}
}

int main( int argc, char **argv )
{
	system_info info;
	if( get_system_info( &info ) )
		return 1;
	auto &selected = pixels::selectOps( info.nCPUType );
	printf( "renderer CPU %x selected %s\n", info.nCPUType, &selected == &pixels::sse2 ? "SSE2" : "fallback" );
	if( &pixels::selectOps( 0 ) != &pixels::fallback ||
	    &pixels::selectOps( CPU_FEATURE_SSE2 ) != &pixels::fallback ||
	    !check( pixels::fallback ) || !check( selected ) )
		return 1;
	if( argc == 1 && !checkServer() )
		return 1;
	if( argc == 2 )
	{
		int count = atoi( argv[1] );
		pixels::Ops scalar = pixels::fallback;
		scalar.copy = scalarCopy;
		scalar.move = scalarMove;
		bench( "scalar", scalar, count );
		bench( "musl", pixels::fallback, count );
		bench( "selected", selected, count );
	}
	puts( "renderer finished" );
	return 0;
}
