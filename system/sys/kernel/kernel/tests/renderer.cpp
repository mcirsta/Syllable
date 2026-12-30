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
#include "../../../appserver/appserver/server/ddriver_mmx.cpp"

static uint32_t blend( uint32_t, uint32_t, int, bool );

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
	view->SetDrawingMode( DM_BLEND );
	view->FillRect( Rect( -1, 4, 17, 11 ), Color32_s( 35, 122, 222, 127 ) );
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
		if( y >= 4 )
			for( int x = 0; x <= 17; ++x )
				expected[y][x] = blend( expected[y][x], 0x7f237ade, 127, false );
		if( memcmp( dst + y * target.GetBytesPerRow(), expected[y], sizeof( expected[y] ) ) )
			ok = false;
	}
	// Clip opposite edges with distinct pitches. Compare the whole surface
	// after conversion and after blending so one operation cannot hide another.
	Bitmap narrow( 35, 7, CS_RGB16, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	View *small = new View( narrow.GetBounds(), "RGB565" );
	narrow.AddChild( small );
	narrow.Sync();
	uint8_t *packed = narrow.LockRaster();
	memset( packed, 0x55, narrow.GetBytesPerRow() * 7 );
	small->DrawBitmap( &source, Rect( 2, 1, 38, 7 ), Rect( -3, -1, 33, 5 ) );
	narrow.Sync();
	for( int y = 0; y < 7; ++y )
		for( int x = 0; x < 35; ++x )
		{
			uint16_t value = 0x5555;
			if( y < 6 && x < 34 )
				value = COL_TO_RGB16( RGB32_TO_COL( 0xff000000 + ( y + 2 ) * 100 + x + 5 ) );
			if( ( (uint16_t *)( packed + y * narrow.GetBytesPerRow() ) )[x] != value )
				return false;
			if( x < 32 && y < 6 )
				expected[y + 3][x + 65] = COL_TO_RGB32( RGB16_TO_COL( value ) );
		}
	view->SetDrawingMode( DM_COPY );
	view->DrawBitmap( &narrow, narrow.GetBounds(), Rect( 65, 3, 99, 9 ) );
	target.Sync();
	for( int y = 0; y < 9; ++y )
		if( memcmp( dst + y * target.GetBytesPerRow(), expected[y], sizeof( expected[y] ) ) )
			return false;
	narrow.UnlockRaster();

	Bitmap alpha( 43, 7, CS_RGBA32 );
	uint8_t *pixels = alpha.LockRaster();
	for( int y = 0; y < 7; ++y )
		for( int x = 0; x < 43; ++x )
		{
			uint32_t pixel = ( (uint32_t)( x * 7 + y ) << 24 ) | 0x00b25e19;
			( (uint32_t *)( pixels + y * alpha.GetBytesPerRow() ) )[x] = pixel;
			if( x >= 5 && y >= 2 )
				expected[y - 2][x - 5] = blend( expected[y - 2][x - 5], pixel, pixel >> 24, false );
		}
	view->SetDrawingMode( DM_BLEND );
	view->DrawBitmap( &alpha, alpha.GetBounds(), Rect( -5, -2, 37, 4 ) );
	target.Sync();
	for( int y = 0; y < 9; ++y )
		if( memcmp( dst + y * target.GetBytesPerRow(), expected[y], sizeof( expected[y] ) ) )
			return false;
	alpha.UnlockRaster();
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

/* MMX aliases the x87 stack. A missing EMMS leaves no empty register. */
static bool x87Ready()
{
	int value;
	__asm__ volatile ( "fld1; fistpl %0" : "=m"( value ) : : "st" );
	return value == 1;
}

static uint32_t blend( uint32_t dst, uint32_t src, int alpha, bool opaque )
{
	uint32_t result = dst & 0xff000000;
	if( alpha == 255 )
		return ( opaque ? 0xff000000 : result ) | ( src & 0xffffff );
	for( int shift : { 0, 8, 16 } )
	{
		int d = ( dst >> shift ) & 255, s = ( src >> shift ) & 255;
		result |= ( ( d * ( 256 - alpha ) + s * alpha ) >> 8 ) << shift;
	}
	return result;
}

static bool checkMMX()
{
	using namespace os;
	uint8_t *src = page(), *dst = page(), *mask = page();
	uint32_t expected[1024];
	// All input colours, plus the 1-3 pixel tails right at a guard page.
	for( int base = -31; base < 65536; base += base < 0 ? 1 : 1024 )
	{
		int w = base < 0 ? -base : 1024;
		auto s = (uint16_t *)( src + 4096 ) - w;
		auto d = (uint32_t *)( dst + 4096 ) - w;
		memset( dst, 0x55, 4096 );
		memset( expected, 0x55, 4096 );
		for( int x = 0; x < w; ++x )
		{
			s[x] = base + x;
			expected[1024 - w + x] = COL_TO_RGB32( RGB16_TO_COL( s[x] ) );
		}
		mmx_rgb16_to_rgb32( (uint8_t *)s, (uint8_t *)d, w );
		emms();
		if( !x87Ready() || memcmp( dst, expected, 4096 ) )
			return false;
		memset( src, 0x55, 4096 );
		mmx_rgb32_to_rgb16( (uint8_t *)d, (uint8_t *)s, w );
		emms();
		if( !x87Ready() )
			return false;
		for( int x = -1; x < w; ++x )
			if( s[x] != ( x < 0 ? 0x5555 : (uint16_t)( base + x ) ) )
				return false;
	}

	// Exercise all pairs of natural 16- and 32-bit alignments modulo 16.
	for( int i = 0; i < 8; ++i )
		for( int j = 0; j < 4; ++j )
		{
			auto s = (uint16_t *)src + i;
			auto d = (uint32_t *)dst + j;
			for( int x = 0; x < 19; ++x )
				s[x] = x * 3367;
			mmx_rgb16_to_rgb32( (uint8_t *)s, (uint8_t *)d, 19 );
			emms();
			for( int x = 0; x < 19; ++x )
				if( d[x] != COL_TO_RGB32( RGB16_TO_COL( s[x] ) ) )
					return false;
			memset( s, 0, 38 );
			mmx_rgb32_to_rgb16( (uint8_t *)d, (uint8_t *)s, 19 );
			emms();
			for( int x = 0; x < 19; ++x )
				if( s[x] != x * 3367 )
					return false;
		}

	for( bool opaque : { false, true } )
		for( int w : { 1, 2, 3, 5, 17, 256 } )
		{
			int dp = w + 3, sp = w + 7, mp = w + 9;
			auto d = (uint32_t *)( dst + 4096 ) - w - dp;
			auto s = (uint32_t *)( src + 4096 ) - w - sp;
			auto m = mask + 4096 - w - mp;
			const uint32_t color = 0x7f237ade;
			for( int op = 0; op < 3; ++op )
			{
				memset( dst, 0xa5, 4096 );
				memset( expected, 0xa5, 4096 );
				for( int y = 0; y < 2; ++y )
					for( int x = 0; x < w; ++x )
					{
						int a = y ? 255 - x : x;
						uint32_t pixel = ( (uint32_t)a << 24 ) | ( x * 61993 );
						m[y * mp + x] = a;
						s[y * sp + x] = pixel;
						expected[1024 - w - dp + y * dp + x] =
							blend( 0xa5a5a5a5, op == 1 ? pixel : color, op == 0 ? 127 : a, opaque );
					}
				if( op == 0 )
					mmx_fill_alpha32( d, 3, w, 2, color, opaque ? Bitmap::NO_ALPHA_CHANNEL : 0 );
				else if( op == 1 )
					mmx_blit_alpha32( d, s, w, 2, 3, 7, opaque );
				else
					mmx_render_glyph_over32( d, m, w, 2, color, 3, 9, opaque );
				if( !x87Ready() || memcmp( dst, expected, 4096 ) )
					return false;
			}
		}
	for( auto p : { src, dst, mask } )
		munmap( p - 4096, 3 * 4096 );
	return true;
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
	printf( "CPU paths MMX=%d FXSR=%d SSE=%d SSE2=%d\n",
	        !!( info.nCPUType & CPU_FEATURE_MMX ), !!( info.nCPUType & CPU_FEATURE_FXSAVE ),
	        !!( info.nCPUType & CPU_FEATURE_SSE ), !!( info.nCPUType & CPU_FEATURE_SSE2 ) );
	if( &pixels::selectOps( 0 ) != &pixels::fallback ||
	    &pixels::selectOps( CPU_FEATURE_SSE2 ) != &pixels::fallback ||
	    !check( pixels::fallback ) || !check( selected ) )
		return 1;
	if( ( info.nCPUType & CPU_FEATURE_MMX ) && !checkMMX() )
	{
		puts( "MMX reference comparison failed" );
		return 1;
	}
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
