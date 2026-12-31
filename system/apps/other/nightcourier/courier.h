/* Night Courier. The manual frame benchmark also uses this scene. */
#pragma once

#include <algorithm>
#include <cmath>
#include <gui/bitmap.h>
#include <gui/desktop.h>
#include <gui/view.h>
#include <gui/window.h>
#include <util/application.h>

namespace courier
{
using namespace os;

constexpr int width = 640, height = 360;
static const Rect home( 48, 64, 48 + width - 1, 64 + height - 1 );

static uint32_t mix( uint32_t a, uint32_t b, int n, int scale )
{
	uint32_t color = 0xff000000;
	for( int s = 0; s <= 16; s += 8 )
		color |= ( ( ( a >> s & 255 ) * ( scale - n ) + ( b >> s & 255 ) * n ) / scale ) << s;
	return color;
}

/* The skyline wraps horizontally. Generate the shared artwork once. */
static void skyline( Bitmap &image )
{
	uint8_t *pixels = image.LockRaster();
	unsigned seed = 391;
	auto random = [&]( int n ) { seed = seed * 1664525 + 1013904223; return int( ( seed >> 8 ) % n ); };
	auto box = [&]( int x, int y, int w, int h, uint32_t color ) {
		for( int j = y; j < y + h; ++j )
		{
			auto row = (uint32_t *)( pixels + j * image.GetBytesPerRow() );
			for( int i = x; i < x + w; ++i )
				row[( i + width ) % width] = 0xff000000 | color;
		}
	};
	for( int y = 0; y < 264; ++y )
		box( 0, y, width, 1, y < 144 ? mix( 0x10143c, 0x854181, y, 144 ) : mix( 0x854181, 0xff9267, y - 144, 120 ) );
	for( int i = 0; i < 165; ++i )
	{
		int x = random( width ), y = random( 142 );
		box( x, y, 1, 1, 0xffdfbf );
		if( i % 12 == 0 )
		{
			box( x - 2, y + 2, 5, 1, 0xe7d8fc );
			box( x, y, 1, 5, 0xe7d8fc );
		}
	}
	for( int y = -72; y <= 72; ++y )
	{
		int r = int( sqrt( 72 * 72 - y * y ) );
		if( y < 0 || y % 9 > y / 16 )
			box( 457 - r, 143 + y, 2 * r + 1, 1, mix( 0xffef99, 0xff5066, y + 72, 144 ) );
	}
	for( int layer = 0; layer < 3; ++layer )
	{
		const uint32_t wall[] = { 0x85416f, 0x42295c, 0x171938 };
		for( int x = 0; x < width; )
		{
			int w = 12 + random( 27 ), y = 205 + layer * 12 - random( 70 );
			box( x, y, w, 264 - y, wall[layer] );
			box( x + 3, y - 6, w / 2, 6, wall[layer] );
			if( random( 4 ) == 0 )
			{
				box( x + 6, y - 27, 1, 21, wall[layer] );
				box( x + 5, y - 28, 3, 2, 0xff7377 );
			}
			if( layer )
				for( int j = y + 4; j < 260; j += 6 )
					for( int k = 3; k < w - 3; k += 5 )
						if( random( 3 ) == 0 )
							box( x + k, j, 3, 2, random( 4 ) ? 0x9168ab : 0xffac78 );
			if( layer == 2 && w > 26 )
				box( x, y + 6, 2, 32, random( 2 ) ? 0x45dcd4 : 0xff5986 );
			x += w + random( 6 );
		}
	}
	for( int y = 264; y < height; ++y )
	{
		box( 0, y, width, 1, mix( 0x593774, 0x0b1634, y - 264, 96 ) );
		int r = random( 60 ) + 8;
		box( 457 - r + random( 30 ), y, r * 2, 1, mix( 0xff9967, 0x311e55, y - 264, 96 ) );
		for( int i = 0; i < 8; ++i )
			box( random( width ), y, 2 + random( 35 ), 1, random( 2 ) ? 0x211c4a : 0x765490 );
	}
	image.UnlockRaster();
}

static void ship( Bitmap &image, int scale, bool player )
{
	const char *pattern[] = {
		"      ##                ",
		"      #++#              ",
		"       #+++#   ####     ",
		"      ###+++###oooo#    ",
		"   ~~~#..+++++oooooo##  ",
		"~~~~**#...++++++++++++##",
		"   ~~~#....*********### ",
		"      ###+++########    ",
		"       #+++#            ",
		"      #++#              ",
		"      ##                "
	};
	uint8_t *pixels = image.LockRaster();
	for( int y = 0; y < 11 * scale; ++y )
	{
		auto row = (uint32_t *)( pixels + y * image.GetBytesPerRow() );
		for( int x = 0; x < 24 * scale; ++x )
		{
			uint32_t color = 0;
			switch( pattern[y / scale][x / scale] )
			{
				case '#': color = 0xff10132a; break;
				case '.': color = 0xff485c91; break;
				case '+': color = player ? 0xffe6fffd : 0xffffac65; break;
				case 'o': color = player ? 0xff28cddd : 0xffb34576; break;
				case '*': color = 0xfffff79b; break;
				case '~': color = player ? 0xaa00ffff : 0xaaff5080; break;
			}
			row[player ? x : 24 * scale - x - 1] = color;
		}
	}
	image.UnlockRaster();
}

class Flight : public View
{
public:
	Flight() : View( home - home.LeftTop(), "flight", CF_FOLLOW_ALL, WID_WILL_DRAW ),
		sky( width, height, CS_RGB32 ),
		courier( 72, 33, CS_RGBA32 ), drone( 48, 22, CS_RGBA32 )
	{
		skyline( sky );
		ship( courier, 3, true );
		ship( drone, 2, false );
	}

	void Paint( const Rect & ) override { Draw( tick ); }

protected:
	void Background( int offset )
	{
		Rect bounds = GetBounds();
		int w = int( bounds.Width() ) + 1, h = int( bounds.Height() ) + 1;
		SetDrawingMode( DM_COPY );
		if( offset )
		{
			int split = w * ( width - offset ) / width;
			if( split > 0 )
				DrawBitmap( &sky, Rect( offset, 0, width - 1, height - 1 ), Rect( 0, 0, split - 1, h - 1 ) );
			if( split < w )
				DrawBitmap( &sky, Rect( 0, 0, offset - 1, height - 1 ), Rect( split, 0, w - 1, h - 1 ) );
		}
		else
			DrawBitmap( &sky, sky.GetBounds(), bounds );
	}

	void Ships( int step, Rect *previous = nullptr )
	{
		int w = int( GetBounds().Width() ) + 1, h = int( GetBounds().Height() ) + 1;
		SetDrawingMode( DM_BLEND );
		for( int i = 0; i < 9; ++i )
		{
			Bitmap &sprite = i ? drone : courier;
			int x = i ? w - ( step * ( 2 + i % 3 ) + i * 139 ) % ( w + 48 ) : w / 6;
			int y = i ? ( h - 28 ) * ( 1 + ( i * 5 ) % 8 ) / 9 + int( 10 * sin( step * .055 + i ) )
			          : int( h * altitude + 6 * sin( step * .08 ) ) - 16;
			Rect target = sprite.GetBounds() + Point( x, y );
			if( previous )
				previous[i] = target;
			DrawBitmap( &sprite, sprite.GetBounds(), target );
		}
	}

	void Draw( int step )
	{
		tick = step;
		Background( step % width );
		Ships( step );
	}

	int tick = 0;
	float altitude = .42f;
	Bitmap sky;

private:
	Bitmap courier, drone;
};

static Rect screen()
{
	IPoint size = Desktop().GetResolution();
	return Rect( 0, 0, size.x - 1, size.y - 1 );
}

class Demo : public Flight
{
public:
	void TimerTick( int ) override
	{
		if( paused )
			return;
		Draw( ( tick + 1 ) % 60000 );
		GetWindow()->Sync();
	}

	void MouseDown( const Point &p, uint32_t ) override
	{
		MakeFocus();
		altitude = std::clamp( p.y / ( GetBounds().Height() + 1 ), .1f, .9f );
		RedrawIfPaused();
	}

	void KeyDown( const char *key, const char *, uint32_t ) override
	{
		switch( *key )
		{
			case ' ':
				paused = !paused;
				if( paused )
					GetWindow()->RemoveTimer( this, 1 );
				else
					GetWindow()->AddTimer( this, 1, 1000000 / 60, false );
				return;
			case 'w': altitude = std::max( .1f, altitude - .1f ); break;
			case 's': altitude = std::min( .9f, altitude + .1f ); break;
			case 'f':
			{
				Window *win = GetWindow();
				if( !fullscreen )
					saved = win->GetFrame();
				fullscreen = !fullscreen;
				win->SetFlags( fullscreen ? WND_NO_BORDER : 0 );
				win->SetFrame( fullscreen ? screen() : saved );
				break;
			}
			case 'q': case 27: GetWindow()->PostMessage( M_QUIT ); return;
			default: return;
		}
		RedrawIfPaused();
	}

	bool paused = false;
	bool fullscreen = false;

private:
	void RedrawIfPaused()
	{
		if( paused )
		{
			Draw( tick );
			GetWindow()->Sync();
		}
	}

	Rect saved;
};

class Cockpit : public Window
{
public:
	explicit Cockpit( Demo *view ) : Window( home, "courier", "Night Courier    |    W / S or click to steer    F fullscreen    Space pause    Q quit" ),
		pilot( view )
	{
		SetSizeLimits( Point( 319, 179 ), Point( 4095, 4095 ) );
		AddChild( pilot );
		pilot->MakeFocus();
		AddTimer( pilot, 1, 1000000 / 60, false );
	}

	void DesktopActivated( int, bool active ) override
	{
		RemoveTimer( pilot, 1 );
		if( active && !pilot->paused )
			AddTimer( pilot, 1, 1000000 / 60, false );
	}

	bool OkToQuit() override
	{
		Application::GetInstance()->PostMessage( M_QUIT );
		return true;
	}

private:
	Demo *pilot;
};

} // namespace courier
