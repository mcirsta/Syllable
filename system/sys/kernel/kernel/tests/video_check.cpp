/* Off-image pixel checks. Exercise the same shared object as the player. */
#include <media/video.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace os;

#define CHECK(x) do { if( !( x ) ) { printf( "pixel failure line %d\n", __LINE__ ); exit( 1 ); } } while( 0 )

int main()
{
	VideoConverter c;
	uint8_t y[48*24], u[24*12], v[24*12], out[100*32];
	VideoPicture p{ 19, 9, { y+48*8, u+24*4, v+24*4 }, { -48, -24, -24 } };
	for( int i = 0; i < 48*24; ++i )
		y[i] = i * 31 + 23;
	for( int i = 0; i < 24*12; ++i )
	{
		u[i] = i * 17;
		v[i] = 247 - i * 29;
	}
	for( bool hd : { false, true } )
	for( bool full : { false, true } )
	{
		p.matrix = hd ? VideoPicture::BT709 : VideoPicture::BT601;
		p.fullRange = full;
		memset( out, 73, sizeof out );
		CHECK( c.Convert( p, out+1, 8*93+76, 93, 19, 9 ) == 0 );
		CHECK( c.Convert( p, out+1000, 900, 45, 19, 9, VideoConverter::RGB565 ) == 0 );
		double kr = hd ? .2126 : .299, kb = hd ? .0722 : .114;
		for( int j = 0; j < 9; ++j )
		{
			for( int i = 0; i < 19; ++i )
			{
				double l = ( p.plane[0][i-48*j] - ( full ? 0 : 16 ) ) * ( full ? 1 : 255./219 );
				double b = l + ( p.plane[1][i/2-24*(j/2)] - 128 ) * ( full ? 1 : 255./224 ) * 2*(1-kb);
				double r = l + ( p.plane[2][i/2-24*(j/2)] - 128 ) * ( full ? 1 : 255./224 ) * 2*(1-kr);
				double g = ( l - kr*r - kb*b ) / ( 1 - kr - kb );
				auto a = out + 1 + j*93 + i*4;
				int k = 0;
				for( double val : { b,g,r } )
					CHECK( std::abs( a[k++] - std::clamp( int( round( val ) ), 0, 255 ) ) <= 1 );
				CHECK( a[3] == 255 );
				uint16_t pix;
				memcpy( &pix, out+1000+j*45+i*2, 2 );
				CHECK( pix == ( ( a[2]>>3 )<<11 | ( a[1]>>2 )<<5 | ( a[0]>>3 ) ) );
			}
			CHECK( out[j*93] == 73 && out[j*93+77] == 73 );
		}
	}
	CHECK( c.Convert( p, out, 8*93+75, 93, 19, 9 ) < 0 );
	memset( u, 128, sizeof u );
	memset( v, 128, sizeof v );
	p = { 48,24,{y,u,v},{48,24,24} };
	p.fullRange = true;
	for( int j = 0; j < 24; ++j )
		for( int i = 0; i < 48; ++i )
			y[j*48+i] = i + j;
	for( int n : { 2,3,4,6 } )
	{
		p.width = n*8;
		p.height = n*4;
		CHECK( c.Convert( p, out, sizeof out, 32, 8, 4 ) == 0 );
		for( int i = 0; i < 32; ++i )
			CHECK( out[i*4] == ( i/8 + i%8 + 1 ) * n - 1 );
	}
	p.aspectNum = 2;
	int w = 640, h = 360;
	CHECK( p.Fit( w,h ) && w == 640 && h == 160 );
	p.width = p.height = 2;
	y[0] = 0; y[1] = 100; y[48] = 80; y[49] = 120;
	CHECK( c.Convert( p, out, sizeof out, 12, 3, 3, VideoConverter::RGB32, VideoConverter::Bilinear ) == 0 );
	CHECK( out[0] == 0 && out[16] == 75 && out[32] == 120 );
	CHECK( c.Convert( p, out, sizeof out, 12, 3, 3, VideoConverter::RGB32, VideoConverter::Nearest ) == 0 );
	CHECK( out[16] == 120 );
	p.stride[0] = 1;
	CHECK( c.Convert( p, out, sizeof out, 8, 2, 2 ) < 0 );
	// Odd width and negative strides, including the SSE2 tail. Preserve
	// the full 10-bit values until after filtering and saturate white.
	uint16_t ten[3][48*24];
	for( int i = 0; i < 48*24; ++i )
	{
		ten[0][i] = ( i%19 == 18 ? 1023 : 4*( i%240 )+2 );
		ten[1][i] = ten[2][i] = 512;
	}
	p = { 19,9,{}, {-96,96,96} };
	p.depth = 10;
	p.fullRange = true;
	for( int i = 0; i < 3; ++i )
		p.plane[i] = reinterpret_cast<const uint8_t *>( ten[i] + ( i ? 0 : 48*8 ) );
	CHECK( !c.Convert( p, out, sizeof out, 76, 19,9 ) );
	for( int j = 0; j < 9; ++j )
		for( int i = 0; i < 19; ++i )
			CHECK( out[j*76+i*4] == std::min( ( ten[0][(8-j)*48+i]+2 )/4, 255 ) );
	p.stride[0] = 19;
	CHECK( c.Convert( p, out, sizeof out, 76, 19,9 ) < 0 );
	p.stride[0] = 96;
	p.plane[0] = reinterpret_cast<const uint8_t *>( ten[0] );
	p.width = p.height = 4;
	ten[0][0] = 1; ten[0][1] = 2; ten[0][48] = 1; ten[0][49] = 2;
	CHECK( !c.Convert( p, out, sizeof out, 8, 2,2 ) && out[0] == 0 );
	CHECK( !c.Convert( p, out, sizeof out, 8, 2,2, VideoConverter::RGB32, VideoConverter::Bilinear ) && out[0] == 0 );
	puts( "pixels passed" );
}
