/* Opaque rectangles. Pitches and copy widths are bytes, fill widths are
 * pixels. The caller has clipped both rectangles to their own surfaces. */
#ifndef SYLLABLE_SERVER_PIXELS_H
#define SYLLABLE_SERVER_PIXELS_H

#include <emmintrin.h>
#include <stdint.h>
#include <string.h>
#include <syllable/sysinfo.h>

namespace pixels
{
struct Ops
{
	void (*fill)( uint32_t *, int, int, int, uint32_t );
	void (*copy)( uint8_t *, int, const uint8_t *, int, int, int );
	void (*move)( uint8_t *, uint8_t *, int, int, int );
};

__attribute__((target("no-sse,no-sse2,no-mmx")))
static void fill32( uint32_t *dst, int pitch, int width, int height, uint32_t color )
{
	for( int y = 0; y < height; ++y )
		for( int x = 0; x < width; ++x )
			dst[y * ( pitch / 4 ) + x] = color;
}

static void copyRows( uint8_t *dst, int dp, const uint8_t *src, int sp, int bytes, int height )
{
	for( int y = 0; y < height; ++y )
		memcpy( dst + y * dp, src + y * sp, bytes );
}

static void moveRows( uint8_t *dst, uint8_t *src, int pitch, int bytes, int height )
{
	for( int i = 0; i < height; ++i )
	{
		int y = dst > src ? height - i - 1 : i;
		memmove( dst + y * pitch, src + y * pitch, bytes );
	}
}

__attribute__((target("sse2")))
static void fillSSE2( uint32_t *dst, int pitch, int width, int height, uint32_t color )
{
	if( width < 4 )
		return fill32( dst, pitch, width, height, color );

	const __m128i v = _mm_set1_epi32( color );
	for( int y = 0; y < height; ++y )
	{
		uint32_t *p = dst + y * ( pitch / 4 );
		int x = 0;
		for( ; x + 16 < width; x += 16 )
		{
			_mm_storeu_si128( ( __m128i_u * )( p + x ), v );
			_mm_storeu_si128( ( __m128i_u * )( p + x + 4 ), v );
			_mm_storeu_si128( ( __m128i_u * )( p + x + 8 ), v );
			_mm_storeu_si128( ( __m128i_u * )( p + x + 12 ), v );
		}
		for( ; x + 4 < width; x += 4 )
			_mm_storeu_si128( ( __m128i_u * )( p + x ), v );
		/* A solid fill can overlap the preceding store. */
		_mm_storeu_si128( ( __m128i_u * )( p + width - 4 ), v );
	}
}

/* Each load precedes its store even for a one-pixel overlap. */
__attribute__((target("sse2")))
static inline void copy16( uint8_t *dst, const uint8_t *src )
{
	_mm_storeu_si128( ( __m128i_u * )dst, _mm_loadu_si128( ( const __m128i_u * )src ) );
}

/* Load the whole block before writing. This also lets a rightward
 * move issue its stores in ascending order within each block. */
__attribute__((target("sse2")))
static inline void copy64( uint8_t *dst, const uint8_t *src )
{
	const __m128i a = _mm_loadu_si128( ( const __m128i_u * )src );
	const __m128i b = _mm_loadu_si128( ( const __m128i_u * )( src + 16 ) );
	const __m128i c = _mm_loadu_si128( ( const __m128i_u * )( src + 32 ) );
	const __m128i d = _mm_loadu_si128( ( const __m128i_u * )( src + 48 ) );
	_mm_storeu_si128( ( __m128i_u * )dst, a );
	_mm_storeu_si128( ( __m128i_u * )( dst + 16 ), b );
	_mm_storeu_si128( ( __m128i_u * )( dst + 32 ), c );
	_mm_storeu_si128( ( __m128i_u * )( dst + 48 ), d );
}

__attribute__((target("sse2")))
static void copySSE2( uint8_t *dst, int dp, const uint8_t *src, int sp, int bytes, int height )
{
	for( int y = 0; y < height; ++y )
	{
		uint8_t *d = dst + y * dp;
		const uint8_t *s = src + y * sp;
		int x = 0;
		for( ; x + 64 <= bytes; x += 64 )
			copy64( d + x, s + x );
		for( ; x + 16 <= bytes; x += 16 )
			copy16( d + x, s + x );
		for( ; x < bytes; ++x )
			d[x] = s[x];
	}
}

__attribute__((target("sse2")))
static void moveSSE2( uint8_t *dst, uint8_t *src, int pitch, int bytes, int height )
{
	if( dst == src )
		return;
	if( dst < src )
		return copySSE2( dst, pitch, src, pitch, bytes, height );

	/* Different rows need bottom-up order. Only a rightward overlap
	 * on the same row also needs the bytes in reverse order. */
	if( dst - src >= bytes )
	{
		int last = ( height - 1 ) * pitch;
		return copySSE2( dst + last, -pitch, src + last, -pitch, bytes, height );
	}
	for( int y = 0; y < height; ++y )
	{
		uint8_t *d = dst + y * pitch;
		uint8_t *s = src + y * pitch;
		int x = bytes;
		while( x >= 64 )
		{
			x -= 64;
			copy64( d + x, s + x );
		}
		while( x >= 16 )
		{
			x -= 16;
			copy16( d + x, s + x );
		}
		while( x > 0 )
		{
			--x;
			d[x] = s[x];
		}
	}
}

static const Ops fallback = { fill32, copyRows, moveRows };
static const Ops sse2 = { fillSSE2, copySSE2, moveSSE2 };

static inline const Ops &selectOps( int features )
{
	const int required = CPU_FEATURE_FXSAVE | CPU_FEATURE_SSE | CPU_FEATURE_SSE2;
	return ( features & required ) == required ? sse2 : fallback;
}
}
#endif
