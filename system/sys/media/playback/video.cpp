/* YUV420 presentation. Keep FFmpeg and the GUI out of the pixel loops. */
#include <media/video.h>
#include <syllable/sysinfo.h>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <emmintrin.h>
#include <new>
#include <vector>

using namespace os;

bool VideoPicture::Fit( int &w, int &h ) const
{
	if( width <= 0 || height <= 0 || w <= 0 || h <= 0 || aspectNum <= 0 || aspectDen <= 0 )
		return false;
	double ratio = double( width ) * aspectNum / ( double( height ) * aspectDen );
	if( w > h * ratio )
		w = std::max( 1, int( h * ratio + .5 ) );
	else
		h = std::max( 1, int( w / ratio + .5 ) );
	return true;
}

namespace
{
struct Matrix
{
	int offset, y, rv, gu, gv, bu;
};

static Matrix coefficients( const VideoPicture &p )
{
	bool hd = p.matrix == VideoPicture::BT709 || ( p.matrix == VideoPicture::Unspecified && p.height >= 720 );
	if( p.fullRange )
		return hd ? Matrix{ 0,256,403,-48,-120,475 } : Matrix{ 0,256,359,-88,-183,454 };
	return hd ? Matrix{ 16,298,459,-55,-136,541 } : Matrix{ 16,298,409,-100,-208,516 };
}

static int features()
{
	system_info sys;
	return get_system_info( &sys ) == 0 ? sys.nCPUType : 0;
}

static uint32_t clip( int x ) { return std::clamp( x >> 8, 0, 255 ); }

template<bool rgb32>
static void scalar( const Matrix &m, const uint8_t *y, const uint8_t *u, const uint8_t *v,
                    uint8_t *out, int width )
{
	for( int i = 0; i < width; i += 2 )
	{
		int d = *u++ - 128, e = *v++ - 128;
		int red = m.rv * e, green = m.gu * d + m.gv * e, blue = m.bu * d;
		for( int x = i; x < std::min( width, i + 2 ); ++x )
		{
			int c = m.y * ( y[x] - m.offset ) + 128;
			auto r = clip( c + red ), g = clip( c + green ), b = clip( c + blue );
			if constexpr( rgb32 )
			{
				uint32_t pixel = 0xff000000u | r << 16 | g << 8 | b;
				memcpy( out + 4*x, &pixel, 4 );
			}
			else
			{
				uint16_t pixel = ( r >> 3 ) << 11 | ( g >> 2 ) << 5 | ( b >> 3 );
				memcpy( out + 2*x, &pixel, 2 );
			}
		}
	}
}

// Four chroma pairs serve eight pixels in each of two luma rows.
// Use 32-bit products so highlights and out-of-range values saturate
// just as they do in the scalar tail.
__attribute__((target("sse2")))
static void pair32( const Matrix &m, const uint8_t *y, const uint8_t *bottom,
                    const uint8_t *u, const uint8_t *v, uint8_t *out, int pitch, int width )
{
	const __m128i zero = _mm_setzero_si128(), mid = _mm_set1_epi16( 128 );
	const __m128i rv = _mm_set1_epi32( m.rv << 16 ), bu = _mm_set1_epi32( m.bu );
	const __m128i guv = _mm_set1_epi32( ( uint32_t( m.gv ) << 16 ) | uint16_t( m.gu ) );
	const __m128i gain = _mm_set1_epi32( m.y ), bias = _mm_set1_epi32( 128 - m.offset * m.y );
	int x = 0;
	for( ; x + 8 <= width; x += 8 )
	{
		int a, b;
		memcpy( &a, u + x/2, 4 );
		memcpy( &b, v + x/2, 4 );
		__m128i uv = _mm_unpacklo_epi8( _mm_cvtsi32_si128( a ), _mm_cvtsi32_si128( b ) );
		uv = _mm_sub_epi16( _mm_unpacklo_epi8( uv, zero ), mid );
		__m128i red = _mm_madd_epi16( uv, rv ), blue = _mm_madd_epi16( uv, bu );
		__m128i green = _mm_madd_epi16( uv, guv );
		for( int line = 0; line < 2; ++line )
		{
			auto l = _mm_loadl_epi64( reinterpret_cast<const __m128i *>( ( line ? bottom : y ) + x ) );
			l = _mm_unpacklo_epi8( l, zero );
			auto lo = _mm_add_epi32( _mm_madd_epi16( _mm_unpacklo_epi16( l, zero ), gain ), bias );
			auto hi = _mm_add_epi32( _mm_madd_epi16( _mm_unpackhi_epi16( l, zero ), gain ), bias );
			auto r = _mm_packs_epi32( _mm_srai_epi32( _mm_add_epi32( lo, _mm_unpacklo_epi32( red, red ) ), 8 ),
			                         _mm_srai_epi32( _mm_add_epi32( hi, _mm_unpackhi_epi32( red, red ) ), 8 ) );
			auto g = _mm_packs_epi32( _mm_srai_epi32( _mm_add_epi32( lo, _mm_unpacklo_epi32( green, green ) ), 8 ),
			                         _mm_srai_epi32( _mm_add_epi32( hi, _mm_unpackhi_epi32( green, green ) ), 8 ) );
			auto bl = _mm_packs_epi32( _mm_srai_epi32( _mm_add_epi32( lo, _mm_unpacklo_epi32( blue, blue ) ), 8 ),
			                          _mm_srai_epi32( _mm_add_epi32( hi, _mm_unpackhi_epi32( blue, blue ) ), 8 ) );
			auto bg = _mm_packus_epi16( bl, g );
			bg = _mm_unpacklo_epi8( bg, _mm_srli_si128( bg, 8 ) );
			auto ra = _mm_unpacklo_epi8( _mm_packus_epi16( r, r ), _mm_set1_epi8( -1 ) );
			auto dst = reinterpret_cast<__m128i *>( out + line * pitch + x * 4 );
			_mm_storeu_si128( dst, _mm_unpacklo_epi16( bg, ra ) );
			_mm_storeu_si128( dst + 1, _mm_unpackhi_epi16( bg, ra ) );
		}
	}
	for( int line = 0; line < 2 && x < width; ++line )
		scalar<true>( m, ( line ? bottom : y ) + x, u + x/2, v + x/2, out + line*pitch + x*4, width-x );
}

// MMX is useful on early i686 machines for exact half-size filtering.
__attribute__((target("mmx")))
static int halfMMX( const uint8_t *a, const uint8_t *b, uint8_t *out, int width )
{
	const __m64 zero = _mm_setzero_si64(), ones = _mm_set1_pi16( 1 );
	int i = 0;
	for( ; i + 4 <= width; i += 4 )
	{
		__m64 p, q;
		memcpy( &p, a + 2*i, 8 );
		memcpy( &q, b + 2*i, 8 );
		auto lo = _mm_add_pi16( _mm_unpacklo_pi8( p, zero ), _mm_unpacklo_pi8( q, zero ) );
		auto hi = _mm_add_pi16( _mm_unpackhi_pi8( p, zero ), _mm_unpackhi_pi8( q, zero ) );
		auto sum = _mm_packs_pi32( _mm_madd_pi16( lo, ones ), _mm_madd_pi16( hi, ones ) );
		sum = _mm_srli_pi16( _mm_add_pi16( sum, _mm_set1_pi16( 2 ) ), 2 );
		int result = _mm_cvtsi64_si32( _mm_packs_pu16( sum, zero ) );
		memcpy( out + i, &result, 4 );
	}
	_mm_empty();
	return i;
}

template<int factor>
static void box( const uint8_t *src, int pitch, uint8_t *out, int width, bool mmx )
{
	int i = 0;
	if constexpr( factor == 2 )
		if( mmx )
			i = halfMMX( src, src + pitch, out, width );
	constexpr int area = factor * factor;
	for( ; i < width; ++i )
	{
		int sum = area / 2;
		for( int y = 0; y < factor; ++y )
			for( int x = 0; x < factor; ++x )
				sum += src[y * pitch + factor * i + x];
		out[i] = sum / area;
	}
}

struct Tap { int a, b, weight; };

static void axis( std::vector<Tap> &taps, int src, int dst, int div, int site )
{
	int count = ( src + div - 1 ) / div;
	taps.resize( ( dst + div - 1 ) / div );
	for( size_t i = 0; i < taps.size(); ++i )
	{
		// Align pixel centres. For chroma sample at the centre of the
		// output pair and account for the coded source sample position.
		int pos = ( ( int( i ) * 256 + 128 ) * int64_t( src ) / dst ) - ( 128 + site ) / div;
		pos = std::clamp( pos, 0, ( count - 1 ) * 256 );
		taps[i] = { pos >> 8, std::min( ( pos >> 8 ) + 1, count - 1 ), pos & 255 };
	}
}

// Keep the two extra bits through filtering. Only the rows consumed by
// the existing RGB routines are narrowed, never an intermediate frame.
static inline int word( const uint8_t *src, int i )
{
	uint16_t value;
	memcpy( &value, src + 2*i, sizeof value );
	return value;
}

static inline uint8_t narrow( int value )
{
	return std::min( ( value + 2 ) >> 2, 255 );
}

__attribute__((target("sse2")))
static int narrow10( const uint8_t *src, uint8_t *out, int width )
{
	const auto bias = _mm_set1_epi16( 2 );
	int x = 0;
	for( ; x+16 <= width; x += 16 )
	{
		auto a = _mm_loadu_si128( reinterpret_cast<const __m128i *>( src+2*x ) );
		auto b = _mm_loadu_si128( reinterpret_cast<const __m128i *>( src+2*x+16 ) );
		a = _mm_srli_epi16( _mm_add_epi16( a, bias ), 2 );
		b = _mm_srli_epi16( _mm_add_epi16( b, bias ), 2 );
		_mm_storeu_si128( reinterpret_cast<__m128i *>( out+x ), _mm_packus_epi16( a, b ) );
	}
	return x;
}

struct Scale
{
	std::vector<Tap> col, row;
	void sample10( const VideoPicture &p, int plane, int y, int width, int factor,
	               uint8_t *out, bool simd, bool nearest ) const
	{
		const auto src = p.plane[plane];
		int stride = p.stride[plane];
		if( factor )
		{
			auto line = src + y * factor * stride;
			if( factor == 1 )
			{
				int x = simd ? narrow10( line, out, width ) : 0;
				for( ; x < width; ++x )
					out[x] = narrow( word( line, x ) );
				return;
			}
			int divisor = 4 * factor * factor;
			for( int x = 0; x < width; ++x )
			{
				int sum = divisor/2;
				for( int j = 0; j < factor; ++j )
					for( int i = 0; i < factor; ++i )
						sum += word( line + j*stride, x*factor+i );
				out[x] = std::min( sum/divisor, 255 );
			}
			return;
		}
		auto t = row[y];
		auto a = src + t.a * stride, b = src + t.b * stride;
		for( int x = 0; x < width; ++x )
		{
			auto k = col[x];
			if( nearest )
			{
				out[x] = narrow( word( t.weight < 128 ? a : b, k.weight < 128 ? k.a : k.b ) );
				continue;
			}
			int top = ( 256-k.weight ) * word( a, k.a ) + k.weight * word( a, k.b );
			int bottom = ( 256-k.weight ) * word( b, k.a ) + k.weight * word( b, k.b );
			out[x] = std::min( ( top * ( 256-t.weight ) + bottom * t.weight + 131072 ) >> 18, 255 );
		}
	}

	const uint8_t *sample( const VideoPicture &p, int plane, int y, int width, int factor,
	                       uint8_t *out, bool mmx, bool nearest ) const
	{
		auto src = p.plane[plane];
		int stride = p.stride[plane];
		if( factor )
		{
			src += y * factor * stride;
			switch( factor )
			{
				case 1: return src;
				case 2: box<2>( src, stride, out, width, mmx ); break;
				case 3: box<3>( src, stride, out, width, false ); break;
				case 4: box<4>( src, stride, out, width, false ); break;
				case 6: box<6>( src, stride, out, width, false ); break;
			}
			return out;
		}
		auto t = row[y];
		auto a = src + t.a * stride, b = src + t.b * stride;
		if( nearest )
		{
			auto line = t.weight < 128 ? a : b;
			for( int x = 0; x < width; ++x )
				out[x] = line[col[x].weight < 128 ? col[x].a : col[x].b];
		}
		else
		{
			for( int x = 0; x < width; ++x )
			{
				auto k = col[x];
				int top = ( 256-k.weight ) * a[k.a] + k.weight * a[k.b];
				int bottom = ( 256-k.weight ) * b[k.a] + k.weight * b[k.b];
				out[x] = ( top * ( 256-t.weight ) + bottom * t.weight + 32768 ) >> 16;
			}
		}
		return out;
	}
};
}

struct VideoConverter::Plan
{
	int cpu = features();
	int sw = 0, sh = 0, w = 0, h = 0, cx = 0, cy = 0, factor = 0;
	Filter filter = Area;
	Scale luma, chroma;
	std::vector<uint8_t> rows;

	void prepare( const VideoPicture &p, int width, int height, Filter mode )
	{
		if( w == width && h == height && sw == p.width && sh == p.height &&
		    cx == p.chromaX && cy == p.chromaY && mode == filter )
			return;
		w = 0;
		factor = p.width == width && p.height == height ? 1 : 0;
		if( !factor && mode == Area && !( width & 1 ) && !( height & 1 ) )
			for( int n : { 2, 3, 4, 6 } )
				if( p.width == n * width && p.height == n * height )
					factor = n;
		if( !factor )
		{
			axis( luma.col, p.width, width, 1, 0 );
			axis( luma.row, p.height, height, 1, 0 );
			axis( chroma.col, p.width, width, 2, p.chromaX );
			axis( chroma.row, p.height, height, 2, p.chromaY );
		}
		rows.resize( width * 3 + 1 );
		sw = p.width; sh = p.height; cx = p.chromaX; cy = p.chromaY;
		w = width; h = height; filter = mode;
	}
};

VideoConverter::VideoConverter() = default;
VideoConverter::~VideoConverter() { delete plan; }

int VideoConverter::Convert( const VideoPicture &p, uint8_t *dst, size_t bytes, int pitch,
                             int w, int h, Format format, Filter filter )
{
	if( !dst || w < 1 || h < 1 || p.width < 1 || p.height < 1 ||
	    std::max( { w, h, p.width, p.height } ) > 16384 ||
	    p.chromaX < 0 || p.chromaX > 256 || p.chromaY < 0 || p.chromaY > 256 ||
	    ( format != RGB32 && format != RGB565 ) || filter < Nearest || filter > Area )
		return -EINVAL;
	if( p.matrix == VideoPicture::Unsupported || ( p.depth != 8 && p.depth != 10 ) )
		return -ENOTSUP;
	int line = w * ( format == RGB32 ? 4 : 2 );
	if( pitch < line || int64_t( h - 1 ) * pitch + line > bytes ||
	    int64_t( h - 1 ) * pitch + line > INT32_MAX )
		return -EINVAL;
	for( int i = 0; i < 3; ++i )
	{
		int64_t stride = std::abs( int64_t( p.stride[i] ) );
		if( !p.plane[i] || stride < ( p.depth == 10 ? 2 : 1 ) * ( i ? ( p.width+1 )/2 : p.width ) ||
		    stride * ( i ? ( p.height+1 )/2 : p.height ) > INT32_MAX )
			return -EINVAL;
	}
	try
	{
		if( !plan )
			plan = new Plan;
		plan->prepare( p, w, h, filter );
	}
	catch( const std::bad_alloc & ) { return -ENOMEM; }
	constexpr int xmm = CPU_FEATURE_FXSAVE | CPU_FEATURE_SSE | CPU_FEATURE_SSE2;
	bool simd = ( plan->cpu & xmm ) == xmm;
	bool mmx = !simd && ( plan->cpu & CPU_FEATURE_MMX );
	auto m = coefficients( p );
	int cw = ( w + 1 ) / 2;
	auto buf = plan->rows.data();
	for( int y = 0; y < h; y += 2 )
	{
		auto get = [&]( int i, int row, uint8_t *out ) -> const uint8_t * {
			if( p.depth == 10 )
			{
				( i ? plan->chroma : plan->luma ).sample10( p, i, row, i ? cw : w,
					plan->factor, out, simd, filter == Nearest );
				return out;
			}
			return ( i ? plan->chroma : plan->luma ).sample( p, i, row, i ? cw : w,
				plan->factor, out, mmx, filter == Nearest );
		};
		auto u = get( 1, y/2, buf + 2*w );
		auto v = get( 2, y/2, buf + 2*w + cw );
		auto top = get( 0, y, buf );
		auto bottom = y+1 < h ? get( 0, y+1, buf + w ) : nullptr;
		auto out = dst + y * pitch;
		if( simd && bottom && format == RGB32 )
			pair32( m, top, bottom, u, v, out, pitch, w );
		else
		{
			auto fn = format == RGB32 ? scalar<true> : scalar<false>;
			fn( m, top, u, v, out, w );
			if( bottom )
				fn( m, bottom, u, v, out + pitch, w );
		}
	}
	return 0;
}
