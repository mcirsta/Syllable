#include <initializer_list>
#include <vector>
#include <gui/region.h>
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
#include "../../../appserver/appserver/server/scale.h"
#include "../../../appserver/appserver/server/blend.h"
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

/* Put both rows right against a guard page. Compare the entire destination
 * page so a vector store before a short, clipped row also fails. */
template<class Pixel>
static bool checkRows( const pixels::Ops &ops )
{
	uint8_t *input = page(), *output = page();
	uint8_t expected[4096];
	for( int i = 0; i < 4096; ++i )
		input[i] = i * 37 + i / 256;
	for( int w = 1; w <= 67; ++w )
		for( int n : { 1, w, w * 2, w * 3, 83 } )
			for( int factor : { 1, 2, 4 } )
			{
				int width = w * factor;
				uint32_t step = ( n << 16 ) / width;
				auto src = (Pixel *)( input + 4096 ) - n;
				auto dst = (Pixel *)( output + 4096 ) - width;
				memset( expected, 0x55, sizeof( expected ) );
				memset( output, 0x55, 4096 );
				int begin = ( w - 1 ) % 5;
				for( int x = begin; x < width; ++x )
					memcpy( expected + 4096 - ( width - x ) * sizeof( Pixel ), src + ( ( x * step ) >> 16 ), sizeof( Pixel ) );
				pixels::scaleRow( ops, dst + begin, src, width - begin, begin * step, step );
				if( memcmp( output, expected, 4096 ) )
					return false;
			}
	munmap( input - 4096, 3 * 4096 );
	munmap( output - 4096, 3 * 4096 );
	return true;
}

/* Independent per-channel RGB565 reference, including its five-bit alpha. */
static uint16_t blend565( uint16_t d, uint32_t source )
{
	using namespace os;
	uint16_t s = COL_TO_RGB16( RGB32_TO_COL( source ) );
	int a = source >> 27;
	if( a == 31 )
		return s;
	int result = 0;
	for( int shift : { 0, 5, 11 } )
	{
		int mask = shift == 5 ? 63 : 31;
		int from = ( s >> shift ) & mask, to = ( d >> shift ) & mask;
		result |= ( ( from * a + to * ( 32 - a ) ) >> 5 ) << shift;
	}
	return result;
}

static bool checkScaling( bool src16, bool dst16, bool opaque )
{
	using namespace os;
	Bitmap src( 49, 37, src16 ? CS_RGB16 : CS_RGBA32 );
	Bitmap dst( 83, 39, dst16 ? CS_RGB16 : CS_RGB32, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER |
	            ( opaque ? Bitmap::NO_ALPHA_CHANNEL : 0 ) );
	View *v = new View( dst.GetBounds(), "stretch" );
	dst.AddChild( v );
	dst.Sync();
	uint8_t *in = src.LockRaster(), *out = dst.LockRaster();
	const int pitch = dst.GetBytesPerRow();
	const int size = pitch * 39;
	std::vector<uint8_t> expected( size, 0x55 );
	for( int y = 0; y < 37; ++y )
		for( int x = 0; x < 49; ++x )
		{
			uint8_t *row = in + y * src.GetBytesPerRow();
			uint32_t pixel = ( x * 41u + y * 17u ) * 2654435761u;
			if( src16 )
				( (uint16_t *)row )[x] = pixel;
			else
			{
				const unsigned alpha[] = { 0, 1, 7, 8, 127, 128, 247, 248, 254, 255 };
				( (uint32_t *)row )[x] = ( pixel & 0xffffff ) | ( alpha[( x + y ) % 10] << 24 );
			}
		}

	Region tiles[2];
	for( int y = 0; y < 39; y += 7 )
		for( int x = 0; x < 83; x += 11 )
			tiles[( x / 11 + y / 7 ) & 1].Include( IRect( x, y, x + 10, y + 6 ) );

	struct Size { int w, h, dw, dh; };
	const Size cases[] = { { 39, 18, 78, 36 }, { 19, 9, 76, 36 }, { 44, 32, 22, 16 },
	                       { 38, 29, 65, 34 }, { 43, 31, 29, 17 }, { 41, 12, 41, 35 },
	                       { 1, 1, 67, 33 }, { 31, 15, 1, 1 }, { 2, 1, 6, 3 } };
	for( int mode = 0; mode <= ( src16 ? 0 : 1 ); ++mode )
		for( auto c : cases )
		{
			memset( expected.data(), 0x55, size );
			int left = c.dw > 50 ? -3 : 2, top = c.dh > 30 ? -1 : 3;
			Rect srcRect( 2, 3, 1 + c.w, 2 + c.h );
			Rect dstRect( left, top, left + c.dw - 1, top + c.dh - 1 );
			for( int y = 0; y < c.dh; ++y )
				for( int x = 0; x < c.dw; ++x )
				{
					if( x + left < 0 || y + top < 0 )
						continue;
					int sx = 2 + ( x * ( ( c.w << 16 ) / c.dw ) >> 16 );
					int sy = 3 + ( y * ( ( c.h << 16 ) / c.dh ) >> 16 );
					uint8_t *s = in + sy * src.GetBytesPerRow();
					uint32_t sample = src16 ? COL_TO_RGB32( RGB16_TO_COL( ( (uint16_t *)s )[sx] ) ) : ( (uint32_t *)s )[sx];
					uint8_t *d = expected.data() + ( y + top ) * pitch;
					if( dst16 )
						( (uint16_t *)d )[x + left] = mode ? blend565( 0x5555, sample ) : COL_TO_RGB16( RGB32_TO_COL( sample ) );
					else
						( (uint32_t *)d )[x + left] = mode ? blend( 0x55555555, sample, sample >> 24, opaque ) : sample;
				}

			v->SetDrawingMode( mode ? DM_BLEND : DM_COPY );
			for( int parts : { 1, 2 } )
			{
				memset( out, 0x55, size );
				for( int i = 0; i < parts; ++i )
				{
					if( parts > 1 )
						v->SetDrawingRegion( tiles[i] );
					v->DrawBitmap( &src, srcRect, dstRect );
				}
				v->ClearDrawingRegion();
				dst.Sync();
				if( memcmp( out, expected.data(), size ) )
				{
					printf( "scaling mismatch %d/%d opaque %d blend %d %dx%d to %dx%d parts %d\n",
					        src16, dst16, opaque, mode, c.w, c.h, c.dw, c.dh, parts );
					return false;
				}
			}
		}
	src.UnlockRaster();
	dst.UnlockRaster();
	return true;
}

/* The old scaler sampled an input pixel once before writing its copies.
 * In-place blending must keep that value even across a write to the source. */
static bool checkInPlace()
{
	using namespace os;
	Bitmap canvas( 25, 2, CS_RGBA32, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	View *v = new View( canvas.GetBounds(), "overlap" );
	canvas.AddChild( v );
	canvas.Sync();
	auto row = (uint32_t *)canvas.LockRaster();
	uint32_t expected[25];
	for( int mode = 0; mode < 2; ++mode )
	{
		for( int i = 0; i < 25; ++i )
			row[i] = expected[i] = 0x80000000u + i * 0x070b09;
		for( int i = 0; i < 10; ++i )
		{
			uint32_t sample = expected[6 + i];
			for( int j = i * 2; j < i * 2 + 2; ++j )
				expected[j] = mode ? blend( expected[j], sample, 128, false ) : sample;
		}
		v->SetDrawingMode( mode ? DM_BLEND : DM_COPY );
		v->DrawBitmap( &canvas, Rect( 6, 0, 15, 0 ), Rect( 0, 0, 19, 0 ) );
		canvas.Sync();
		if( memcmp( row, expected, sizeof( expected ) ) )
			return false;
	}
	canvas.UnlockRaster();
	return true;
}

/* End the second row at the guard page. Mix masks with endpoint groups
 * and vary the destination alpha independently of the source. */
static bool checkAlphaSSE2()
{
	uint8_t *src = page(), *dst = page(), *mask = page();
	uint32_t expected[1024];
	for( bool opaque : { false, true } )
		for( int w : { 1, 3, 4, 5, 7, 8, 10, 15, 17, 256 } )
		{
			int dp = w + 3, sp = w + 5, mp = w + 7;
			auto d = (uint32_t *)( dst + 4096 ) - w - dp;
			auto s = (uint32_t *)( src + 4096 ) - w - sp;
			auto m = mask + 4096 - w - mp;
			for( int op = 0; op < 2 + ( w == 5 ? 256 : 3 ); ++op )
			{
				unsigned a = w == 5 ? op - 2 : op == 2 ? 0 : op == 3 ? 127 : 255;
				const uint32_t color = ( a << 24 ) | 0x4abc93;
				memset( expected, 0x69, sizeof( expected ) );
				for( int y = 0; y < 2; ++y )
					for( int x = 0; x < w; ++x )
					{
						int i = 1024 - w - dp + y * dp + x;
						expected[i] = i * 0x5aa5cd23u;
						m[y * mp + x] = y ? ( x & 4 ? 255 : 0 ) : x;
						s[y * sp + x] = (uint32_t)m[y * mp + x] << 24 | ( x * 61993 );
					}
				memcpy( dst, expected, 4096 );
				for( int y = 0; y < 2; ++y )
					for( int x = 0; x < w; ++x )
					{
						auto &v = expected[1024 - w - dp + y * dp + x];
						v = blend( v, op == 0 ? s[y * sp + x] : color, op < 2 ? m[y * mp + x] : a, opaque );
					}
				if( op == 0 )
					pixels::blitAlphaSSE2( d, dp * 4, s, sp * 4, w, 2, opaque );
				else if( op == 1 )
					pixels::glyphSSE2( d, dp * 4, m, mp, w, 2, color, opaque );
				else
					pixels::fillAlphaSSE2( d, dp * 4, w, 2, color, opaque );
				if( memcmp( dst, expected, 4096 ) )
					return false;
			}
		}
	for( auto p : { src, dst, mask } )
		munmap( p - 4096, 3 * 4096 );
	return true;
}

/* Capture actual glyph coverage with a fully opaque pen. Check the same
 * glyph independently in the three drawing modes, including pen changes. */
static bool checkText()
{
	using namespace os;
	Bitmap canvas( 153, 64, CS_RGBA32, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	View *v = new View( canvas.GetBounds(), "type" );
	canvas.AddChild( v );
	canvas.Sync();
	uint8_t *out = canvas.LockRaster();
	const int size = 64 * canvas.GetBytesPerRow();
	std::vector<uint8_t> image( size );
	memset( out, 0, size );
	v->SetDrawingMode( DM_BLEND );
	v->SetFgColor( Color32_s( 255, 255, 255 ) );
	v->DrawString( Point( 4, 24 ), "W" );
	canvas.Sync();
	memcpy( image.data(), out, size );
	bool ink = false;
	for( auto mode : { DM_COPY, DM_OVER, DM_BLEND } )
		for( int change : { 0, 0, 1 } )
		{
			Color32_s fg( 20 + change, 237, 17, 193 ), bg( 233, 3, 51 );
			memset( out, 0x55, size );
			v->SetDrawingMode( mode );
			v->SetFgColor( fg );
			v->SetBgColor( bg );
			v->DrawString( Point( 4, 24 ), "W" );
			canvas.Sync();
			for( int i = 0; i < size; i += 4 )
			{
				unsigned cover = image[i + 3];
				ink |= cover > 0;
				uint32_t expected = 0x55555555;
				if( mode == DM_BLEND && image[i] )
					expected = ( (uint32_t)fg & 0xffffff ) | ( ( fg.alpha * cover / 255 ) << 24 );
				else if( mode == DM_OVER )
					expected = blend( expected, fg, cover, false );
				else if( mode == DM_COPY && cover )
				{
					auto channel = [&]( int a, int b ) { return a + ( b - a ) * (int)cover / 255; };
					expected = Color32_s( channel( bg.red, fg.red ), channel( bg.green, fg.green ),
					                      channel( bg.blue, fg.blue ), cover == 255 ? fg.alpha : 255 );
				}
				if( memcmp( out + i, &expected, 4 ) )
					return false;
			}
		}

	/* RGB565 uses the same coverage but a different packed palette.
	 * Change only the background between draws. */
	Bitmap narrow( 153, 64, CS_RGB16, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	View *text = new View( narrow.GetBounds(), "type16" );
	narrow.AddChild( text );
	narrow.Sync();
	uint8_t *raster = narrow.LockRaster();
	text->SetFgColor( Color32_s( 27, 235, 13 ) );
	for( int bg : { 0, 255 } )
	{
		memset( raster, 0x55, narrow.GetBytesPerRow() * 64 );
		text->SetBgColor( Color32_s( bg, bg, bg ) );
		text->DrawString( Point( 4, 24 ), "W" );
		narrow.Sync();
		for( int y = 0; y < 64; ++y )
			for( int x = 0; x < 153; ++x )
			{
				int a = image[y * canvas.GetBytesPerRow() + x * 4 + 3];
				auto channel = [&]( int fg ) { return bg + ( fg - bg ) * a / 255; };
				Color32_s c( channel( 27 ), channel( 235 ), channel( 13 ) );
				uint16_t value = a ? COL_TO_RGB16( c ) : 0x5555;
				if( ( (uint16_t *)( raster + y * narrow.GetBytesPerRow() ) )[x] != value )
					return false;
			}
	}
	narrow.UnlockRaster();

	Region clips[2];
	for( int x = 0; x < 153; x += 7 )
		clips[( x / 7 ) & 1].Include( IRect( x, 0, x + 6, 63 ) );
	for( auto mode : { DM_COPY, DM_OVER, DM_BLEND } )
		for( int n : { 1, 2 } )
		{
			memset( out, 0x55, size );
			v->SetDrawingMode( mode );
			for( int i = 0; i < n; ++i )
			{
				if( n == 2 )
					v->SetDrawingRegion( clips[i] );
				v->DrawString( Point( -3, 16 ), "Caf\xc3\xa9   0123" );
				v->DrawText( Rect( 0, 20, 152, 40 ), "_Save as...", DTF_UNDERLINES );
				v->DrawSelectedText( Rect( 0, 41, 152, 63 ), "left\tright", IPoint( 2, 44 ), IPoint( 43, 55 ) );
			}
			v->ClearDrawingRegion();
			canvas.Sync();
			if( n == 1 )
				memcpy( image.data(), out, size );
			else if( memcmp( image.data(), out, size ) )
				return false;
		}
	canvas.UnlockRaster();
	return ink;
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
	if( argc == 1 )
	{
		if( !checkRows<uint16_t>( selected ) || !checkRows<uint32_t>( pixels::fallback ) ||
		    !checkRows<uint32_t>( selected ) || !checkServer() || !checkInPlace() )
			return 1;
		for( bool source16 : { false, true } )
			if( !checkScaling( source16, true, false ) || !checkScaling( source16, false, false ) ||
			    !checkScaling( source16, false, true ) )
				return 1;
		puts( "scaled pixels passed" );
		if( &selected == &pixels::sse2 && !checkAlphaSSE2() )
		{
			puts( "SSE2 alpha mismatch" );
			return 1;
		}
		if( !checkText() )
		{
			puts( "text mismatch" );
			return 1;
		}
		puts( "blend and text passed" );
	}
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
