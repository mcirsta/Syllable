/* Opaque nearest-neighbour scaling. The caller supplies distinct rasters.
 * Positions are unsigned 16.16 relative to the source rectangle. */
#ifndef SYLLABLE_SERVER_SCALE_H
#define SYLLABLE_SERVER_SCALE_H

#include "pixels.h"

namespace pixels
{
/* Only full source vectors are loaded. The caller has consumed a
 * clipped prefix and the scalar loop handles the last few samples. */
template<int factor>
__attribute__((target("sse2")))
static int enlargeSSE2( uint32_t *dst, const uint32_t *src, int width )
{
	int i = 0;
	for( ; i + 4 * factor <= width; i += 4 * factor, src += 4 )
	{
		__m128i v = _mm_loadu_si128( (const __m128i_u *)src );
		if constexpr( factor == 2 )
		{
			_mm_storeu_si128( (__m128i_u *)( dst + i ), _mm_unpacklo_epi32( v, v ) );
			_mm_storeu_si128( (__m128i_u *)( dst + i + 4 ), _mm_unpackhi_epi32( v, v ) );
		}
		else
		{
			_mm_storeu_si128( (__m128i_u *)( dst + i ), _mm_shuffle_epi32( v, 0x00 ) );
			_mm_storeu_si128( (__m128i_u *)( dst + i + 4 ), _mm_shuffle_epi32( v, 0x55 ) );
			_mm_storeu_si128( (__m128i_u *)( dst + i + 8 ), _mm_shuffle_epi32( v, 0xaa ) );
			_mm_storeu_si128( (__m128i_u *)( dst + i + 12 ), _mm_shuffle_epi32( v, 0xff ) );
		}
	}
	return i;
}

template<class Pixel>
static void scaleRow( const Ops &ops, Pixel *dst, const Pixel *src, int width, uint32_t x, uint32_t step )
{
	const Pixel *first = src + ( x >> 16 );
	if( step == 65536 )
	{
		ops.copy( (uint8_t *)dst, 0, (const uint8_t *)first, 0, width * sizeof( Pixel ), 1 );
		return;
	}
	if( step == 131072 )
	{
		#pragma GCC novector
		#pragma GCC unroll 4
		for( int i = 0; i < width; ++i )
			dst[i] = first[i * 2];
		return;
	}
	/* A clip can begin part way through a run of equal samples. */
	if( step == 32768 || step == 16384 )
	{
		while( width && ( x & 0xffff ) )
		{
			*dst++ = src[x >> 16];
			x += step;
			--width;
		}
		first = src + ( x >> 16 );
		if constexpr( sizeof( Pixel ) == 4 )
		{
			if( &ops == &sse2 )
			{
				int n = step == 32768 ? enlargeSSE2<2>( dst, first, width ) : enlargeSSE2<4>( dst, first, width );
				first += n / ( step == 32768 ? 2 : 4 );
				dst += n;
				width -= n;
			}
		}
		if( step == 32768 )
		{
			for( ; width >= 2; width -= 2, dst += 2 )
				dst[0] = dst[1] = *first++;
		}
		else
		{
			for( ; width >= 4; width -= 4, dst += 4 )
				dst[0] = dst[1] = dst[2] = dst[3] = *first++;
		}
		for( int i = 0; i < width; ++i )
			dst[i] = *first;
		return;
	}
	#pragma GCC novector
	#pragma GCC unroll 4
	for( int i = 0; i < width; ++i, x += step )
		dst[i] = src[x >> 16];
}
}
#endif
