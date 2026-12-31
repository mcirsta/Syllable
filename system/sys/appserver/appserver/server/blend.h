/* 32-bit blending. Pitches are bytes. SIMD operates on complete groups
 * only. These routines are selected using the same CPU checks as copies. */
#ifndef SYLLABLE_SERVER_BLEND_H
#define SYLLABLE_SERVER_BLEND_H

#include "pixels.h"

namespace pixels
{
static inline uint32_t over( uint32_t d, uint32_t s, unsigned a, bool opaque )
{
	if( a == 255 )
		return ( opaque ? 0xff000000 : d & 0xff000000 ) | ( s & 0xffffff );
	uint32_t rb = d & 0xff00ff, g = d & 0xff00;
	rb += ( ( ( s & 0xff00ff ) - rb ) * a ) >> 8;
	g += ( ( ( s & 0xff00 ) - g ) * a ) >> 8;
	return ( d & 0xff000000 ) | ( rb & 0xff00ff ) | ( g & 0xff00 );
}

/* The existing rounding divides by 256. Map the full endpoint to 256
 * before multiplying. The sum fits in one unsigned word per channel. */
__attribute__((target("sse2")))
static inline __m128i mixSSE2( __m128i d, __m128i s, __m128i a )
{
	return _mm_srli_epi16( _mm_add_epi16( _mm_slli_epi16( d, 8 ),
		_mm_mullo_epi16( _mm_sub_epi16( s, d ), a ) ), 8 );
}

__attribute__((target("sse2")))
static inline __m128i alphaSSE2( __m128i v )
{
	__m128i a = _mm_shufflehi_epi16( _mm_shufflelo_epi16( v, 255 ), 255 );
	return _mm_sub_epi16( a, _mm_cmpeq_epi16( a, _mm_set1_epi16( 255 ) ) );
}

__attribute__((target("sse2")))
static inline __m128i replaceSSE2( __m128i d, __m128i s, __m128i mask )
{
	return _mm_or_si128( _mm_and_si128( mask, s ), _mm_andnot_si128( mask, d ) );
}

__attribute__((target("sse2")))
static void fillAlphaSSE2( uint32_t *dst, int pitch, int width, int height, uint32_t color, bool opaque )
{
	const unsigned alpha = color >> 24;
	if( !alpha )
		return;
	if( alpha == 255 && opaque )
		return sse2.fill( dst, pitch, width, height, color );
	const __m128i zero = _mm_setzero_si128(), rgb = _mm_set1_epi32( 0xffffff );
	const __m128i source = _mm_set1_epi32( color );
	const __m128i s = _mm_unpacklo_epi8( source, zero );
	const __m128i a = _mm_set1_epi16( alpha );
	for( int y = 0; y < height; ++y )
	{
		auto row = dst + y * ( pitch / 4 );
		int x = 0;
		for( ; x + 4 <= width; x += 4 )
		{
			auto p = (__m128i_u *)( row + x );
			const __m128i d = _mm_loadu_si128( p );
			__m128i v = source;
			if( alpha != 255 )
				v = _mm_packus_epi16( mixSSE2( _mm_unpacklo_epi8( d, zero ), s, a ),
				                      mixSSE2( _mm_unpackhi_epi8( d, zero ), s, a ) );
			_mm_storeu_si128( p, replaceSSE2( d, v, rgb ) );
		}
		for( ; x < width; ++x )
			row[x] = over( row[x], color, alpha, opaque );
	}
}

__attribute__((target("sse2")))
static void blitAlphaSSE2( uint32_t *dst, int dp, const uint32_t *src, int sp, int width, int height, bool opaque )
{
	const __m128i zero = _mm_setzero_si128(), rgb = _mm_set1_epi32( 0xffffff );
	for( int y = 0; y < height; ++y )
	{
		auto out = dst + y * ( dp / 4 );
		auto in = src + y * ( sp / 4 );
		int x = 0;
		for( ; x + 4 <= width; x += 4 )
		{
			const __m128i s = _mm_loadu_si128( (const __m128i_u *)( in + x ) );
			const __m128i alpha = _mm_srli_epi32( s, 24 );
			if( _mm_movemask_epi8( _mm_cmpeq_epi32( alpha, zero ) ) == 0xffff )
				continue;
			auto p = (__m128i_u *)( out + x );
			const __m128i full = _mm_cmpeq_epi32( alpha, _mm_set1_epi32( 255 ) );
			if( _mm_movemask_epi8( full ) == 0xffff )
			{
				_mm_storeu_si128( p, opaque ? s : replaceSSE2( _mm_loadu_si128( p ), s, rgb ) );
				continue;
			}
			const __m128i d = _mm_loadu_si128( p );
			const __m128i lo = _mm_unpacklo_epi8( s, zero ), hi = _mm_unpackhi_epi8( s, zero );
			const __m128i v = _mm_packus_epi16( mixSSE2( _mm_unpacklo_epi8( d, zero ), lo, alphaSSE2( lo ) ),
			                                    mixSSE2( _mm_unpackhi_epi8( d, zero ), hi, alphaSSE2( hi ) ) );
			_mm_storeu_si128( p, replaceSSE2( d, v, opaque ? _mm_or_si128( rgb, full ) : rgb ) );
		}
		for( ; x < width; ++x )
			if( in[x] >> 24 )
				out[x] = over( out[x], in[x], in[x] >> 24, opaque );
	}
}

__attribute__((target("sse2")))
static void glyphSSE2( uint32_t *dst, int dp, const uint8_t *mask, int mp, int width, int height, uint32_t color, bool opaque )
{
	const __m128i zero = _mm_setzero_si128(), rgb = _mm_set1_epi32( 0xffffff );
	const __m128i source = _mm_set1_epi32( color | 0xff000000 );
	const __m128i s = _mm_unpacklo_epi8( source, zero );
	for( int y = 0; y < height; ++y )
	{
		auto out = dst + y * ( dp / 4 );
		auto in = mask + y * mp;
		int x = 0;
		for( ; x + 4 <= width; x += 4 )
		{
			uint32_t word;
			memcpy( &word, in + x, 4 );
			if( !word )
				continue;
			auto p = (__m128i_u *)( out + x );
			const __m128i d = _mm_loadu_si128( p );
			if( word == 0xffffffff )
			{
				_mm_storeu_si128( p, opaque ? source : replaceSSE2( d, source, rgb ) );
				continue;
			}
			__m128i a = _mm_unpacklo_epi8( _mm_cvtsi32_si128( word ), zero );
			const __m128i full = _mm_cmpeq_epi16( a, _mm_set1_epi16( 255 ) );
			a = _mm_sub_epi16( a, full );
			a = _mm_unpacklo_epi16( a, a );
			const __m128i v = _mm_packus_epi16( mixSSE2( _mm_unpacklo_epi8( d, zero ), s, _mm_unpacklo_epi32( a, a ) ),
			                                    mixSSE2( _mm_unpackhi_epi8( d, zero ), s, _mm_unpackhi_epi32( a, a ) ) );
			_mm_storeu_si128( p, replaceSSE2( d, v, opaque ? _mm_or_si128( rgb, _mm_unpacklo_epi16( full, full ) ) : rgb ) );
		}
		for( ; x < width; ++x )
			if( in[x] )
				out[x] = over( out[x], color, in[x], opaque );
	}
}
}
#endif
